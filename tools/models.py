#!/usr/bin/env python3
"""Export the 3D models of a DKR ROM as binary glTF 2.0. See docs/formats_models.md for the formats.

usage: models.py extract <version> [--levels] [--objects] [--id N]

Writes assets/<version>/models/{levels,objects}/*.glb and an index.json next to them (never commit them).
Without --levels or --objects both kinds are exported; --id exports a single bank entry.
"""
import argparse
import json
import shutil
import struct
import time
from array import array

import assets as A
from assets import unpack
from versions import VERSIONS

# TriangleBatchInfo flags, shared with the texture header flags
CUTOUT, HIDDEN, NO_COLLISION, DECAL = 0x10, 0x100, 0x200, 0x800
SEMI_TRANSPARENT, WATER, ENVMAP, ANIMATED = 4, 0x2000, 0x8000, 0x10000
PULSING, VERTEX_ALPHA = 0x40000, 0x8000000
CLAMP_S, CLAMP_T = 0x40, 0x80
FLAG_NAMES = {DECAL: "decal", NO_COLLISION: "no_collision", WATER: "water", ENVMAP: "environment_map",
              ANIMATED: "animated_texture", PULSING: "pulsing_light"}
DRAW_BACK = 0x40            # Triangle flag
NO_TEXTURE = 0xFF
STORED_COLOURS = 0xFF       # batch byte 6; every other value is a smoothing group for computed normals

# Behaviours whose instances get their vertex colours from lighting: those for which obj_init_property_flags
# returns bit 0. Read from the jump table of that function; the list is the same in all five builds.
SHADED = {0x01, 0x02, 0x0C, 0x1F, 0x26, 0x28, 0x30, 0x32, 0x36, 0x38, 0x3E, 0x3F, 0x46, 0x48, 0x4A, 0x50, 0x54,
          0x56, 0x5B, 0x5F, 0x60, 0x61, 0x63, 0x64, 0x6D, 0x73}
RACER = 1

# The speed of an animation is set by game code, so this is only a plausible default.
SECONDS_PER_KEYFRAME = 2 / 15

FLOAT, USHORT = 5126, 5123
CLAMP, REPEAT, LINEAR = 33071, 10497, 9729
# The game multiplies colours as stored; glTF wants vertex colours in linear light.
TO_LINEAR = [round(65535 * (c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4))
             for c in (i / 255 for i in range(256))]


# ---------------------------------------------------------------- ROM structures

class Batch:
    def __init__(self, data, offset):
        # head: racer models only, vertices from this one on follow the head matrix; garbage in level models
        (self.texture, self.head, self.vertex, self.triangle, self.group, self.frame, self.flags) = \
            unpack("BbhhBBI", data, offset)


class Mesh:
    """The part that level segments and object models have in common."""

    def __init__(self, data, vertices, triangles, batches, counts):
        nv, nt, nb = counts
        self.vertices = list(struct.iter_unpack(">3h4B", data[vertices:vertices + nv * 10]))
        self.triangles = list(struct.iter_unpack(">4B6h", data[triangles:triangles + nt * 16]))
        rows = [Batch(data, batches + i * 12) for i in range(nb + 1)]   # the last one only marks the end
        self.batches = rows[:-1]
        for batch, following in zip(rows, rows[1:]):
            batch.vertex_end, batch.triangle_end = following.vertex, following.triangle


def texture_refs(data, offset, count):
    """[(number in the 3D texture bank, surface type)]"""
    return [(t, s) for t, _, _, _, s in struct.iter_unpack(">I3BB", data[offset:offset + count * 8])]


class LevelModel:
    def __init__(self, data):
        textures, segments, boxes, _, visibility, bsp = unpack("6I", data)
        ntex, count = unpack("2h", data, 0x18)
        self.textures = texture_refs(data, textures, ntex)
        self.minimap = {"sprite": unpack("i", data, 0x20)[0], "rotation": unpack("H", data, 0x24)[0],
                        "scale": [round(x, 4) for x in unpack("2f", data, 0x28)],
                        "offset": list(unpack("2h", data, 0x30)), "offset_adventure_2": list(unpack("2h", data, 0x34)),
                        "colour": f"{unpack('I', data, 0x38)[0]:06X}"}
        self.bounds = unpack("6h", data, 0x3C)      # min x, max x, min y, max y, min z, max z
        self.boxes = [unpack("6h", data, boxes + 12 * i) for i in range(count)]
        self.segments, self.opaque = [], []
        for i in range(count):
            o = segments + i * 0x44
            vertices, triangles, _, batches = unpack("4I", data, o)
            mesh = Mesh(data, vertices, triangles, batches, unpack("3h", data, o + 0x1C))
            self.segments.append(mesh)
            self.opaque.append(data[o + 0x40])
            for b in mesh.batches:    # what generate_track does: colour (1, 1, x) means grey with opacity x
                for v in range(b.vertex, b.vertex_end):
                    x, y, z, red, green, blue, _ = mesh.vertices[v]
                    if red == green == 1:
                        mesh.vertices[v] = (x, y, z, 128, 128, 128, blue)
                        b.flags |= VERTEX_ALPHA


class ObjectModel:
    def __init__(self, data):
        textures, vertices, triangles, _, _, points = unpack("6I", data)
        npoints, _, spheres, nspheres, ntex, *counts = unpack("2hI5h", data, 0x18)
        batches, self.radius = unpack("If", data, 0x38)
        self.textures = texture_refs(data, textures, ntex)
        self.mesh = Mesh(data, vertices, triangles, batches, counts)
        self.attach_points = unpack(f"{npoints}h", data, points)
        self.spheres = list(struct.iter_unpack(">2h", data[spheres:spheres + nspheres * 2]))
        self.animated_count, indices = unpack("hI", data, 0x4A)
        self.animated = unpack(f"{counts[0]}h", data, indices)      # vertex -> slot in the animation, or -1


def animation(data, count):
    """(keyframes, heads). A keyframe is a flat x, y, z list of offsets from the model's own vertices; a head
    is the pivot x, y, z and the tilt (65536 = full turn) of the matrix used for the head of racers."""
    length, = unpack("I", data)
    heads, frames = [unpack("6h", data, 4)], [list(unpack(f"{count * 3}h", data, 16))]
    pos = 16 + count * 6
    for _ in range(length - 1):
        heads.append(unpack("6h", data, pos))
        frames.append([a + b for a, b in zip(frames[-1], unpack(f"{count * 3}b", data, pos + 12))])
        pos += 12 + count * 3
    return frames, [(h[0], h[1], h[2], h[5]) for h in heads]


def normals(mesh):
    """Vertex normals the way model_init_normals builds them: the sum of the unit face normals of all
    triangles at the same position with the same group number. In group 0xFE every vertex is on its own."""
    keys, sums = {}, {}
    for b in mesh.batches:
        if b.group == STORED_COLOURS:
            if not b.flags & ENVMAP:
                continue
        for v in range(b.vertex, b.vertex_end):
            keys[v] = v if b.group == 0xFE else (b.group, mesh.vertices[v][:3])
        for t in mesh.triangles[b.triangle:b.triangle_end]:
            corners = [b.vertex + i for i in t[1:4]]
            (ax, ay, az), (bx, by, bz), (cx, cy, cz) = (mesh.vertices[v][:3] for v in corners)
            bx, by, bz, cx, cy, cz = bx - ax, by - ay, bz - az, cx - ax, cy - ay, cz - az
            x, y, z = by * cz - bz * cy, bz * cx - bx * cz, bx * cy - by * cx
            size = (x * x + y * y + z * z) ** 0.5 or 1
            for v in corners:
                total = sums.setdefault(keys[v], [0, 0, 0])
                total[0] += x / size
                total[1] += y / size
                total[2] += z / size
    out = {}
    for v, key in keys.items():
        x, y, z = sums.get(key, (0, 0, 0))
        size = (x * x + y * y + z * z) ** 0.5
        out[v] = (x / size, y / size, z / size) if size > 1e-6 else (0, 1, 0)
    return out


# ---------------------------------------------------------------- textures

class Textures:
    """Decoded textures of the 3D bank, cached because models share them."""

    def __init__(self, assets):
        self.entries, self.cache = assets.entries("textures_3d"), {}

    def get(self, number, batch):
        """(name, info, PNG, translucency) of the frame that a batch starts with. Translucency is 0 when every
        texel is opaque, 1 when some are fully transparent and 2 when there are values in between."""
        if number not in self.cache:
            self.cache[number] = A.texture_frames(self.entries[number]), {}
        frames, images = self.cache[number]
        frame = batch.frame >> 2       # material_set steps by (frame << 14) >> 16 textures
        frame = frame if frame < len(frames) else 0
        key = frame, bool(batch.flags & PULSING)
        if key not in images:
            info, rgba = frames[frame]
            width, height, name = info["width"], info["height"], f"tex{number:04}"
            if len(frames) > 1:
                name += f"_{frame:02}"
            if key[1]:      # two images on top of each other that fade in and out; show the first
                height = 16 if width == 64 else 32
                rgba, name = rgba[:width * height * 4], name + "_pulse"
            alpha = set(rgba[3::4])
            images[key] = (name, {**info, "height": height, "frames": len(frames)},
                           A.png(width, height, A.flip(rgba, width)), 2 if alpha - {0, 255} else int(0 in alpha))
        return images[key]


def wrap(size, clamped):
    """material_init can only repeat powers of two up to 64."""
    return CLAMP if clamped or size not in (1, 2, 4, 8, 16, 32, 64) else REPEAT


# ---------------------------------------------------------------- glTF

class Gltf:
    def __init__(self, textures, extras):
        self.binary, self.seen, self.textures = bytearray(), {}, textures
        self.doc = {"asset": {"version": "2.0", "generator": "dkr64-disasm tools/models.py"},
                    "scene": 0, "scenes": [{"name": "model", "nodes": [], "extras": extras}], "nodes": []}

    def add(self, kind, value):
        """Append to a top-level list unless an equal item is there. Returns the index."""
        key = kind, json.dumps(value, sort_keys=True)
        if key not in self.seen:
            self.doc.setdefault(kind, []).append(value)
            self.seen[key] = len(self.doc[kind]) - 1
        return self.seen[key]

    def view(self, data, target=None):
        if (data, target) not in self.seen:
            self.binary += bytes(-len(self.binary) % 4)
            view = {"buffer": 0, "byteOffset": len(self.binary), "byteLength": len(data)}
            if target:
                view["target"] = target
            self.binary += data
            self.doc.setdefault("bufferViews", []).append(view)
            self.seen[data, target] = len(self.doc["bufferViews"]) - 1
        return self.seen[data, target]

    def accessor(self, values, kind, component=FLOAT, target=34962, limits=False):
        """values: flat array("f") or array("H")"""
        size = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[kind]
        data = array(values.typecode, values)
        if struct.pack("=H", 1) != struct.pack("<H", 1):
            data.byteswap()
        out = {"bufferView": self.view(data.tobytes(), target), "componentType": component,
               "count": len(values) // size, "type": kind}
        if component == USHORT and size > 1:
            out["normalized"] = True
        if limits:
            out["min"] = [min(values[i::size]) for i in range(size)]
            out["max"] = [max(values[i::size]) for i in range(size)]
        return self.add("accessors", out)

    def node(self, parent=None, **node):
        self.doc["nodes"].append(node)
        index = len(self.doc["nodes"]) - 1
        if parent is None:
            self.doc["scenes"][-1]["nodes"].append(index)
        else:
            self.doc["nodes"][parent].setdefault("children", []).append(index)
        return index

    def material(self, batch, refs, double_sided, shaded):
        material = {"pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": 1}}
        name, translucency, extras = "untextured", 0, {}
        blended = batch.flags & (SEMI_TRANSPARENT | CUTOUT)
        if batch.texture != NO_TEXTURE:
            number, surface = refs[batch.texture]
            name, info, image, translucency = self.textures.get(number, batch)
            if info["format"] in ("IA16", "IA8", "IA4") or info["format"][:4] == "RGBA" and info["render_mode"] in (0, 2):
                blended = True      # material_init adds the semi-transparent flag for these
            clamp = 0 if batch.flags & PULSING else info["flags"]
            sampler = {"magFilter": LINEAR, "minFilter": LINEAR, "wrapS": wrap(info["width"], clamp & CLAMP_S),
                       "wrapT": wrap(info["height"], clamp & CLAMP_T)}
            texture = {"name": name, "sampler": self.add("samplers", sampler), "source": self.add(
                "images", {"name": name, "mimeType": "image/png", "bufferView": self.view(image)})}
            material["pbrMetallicRoughness"]["baseColorTexture"] = {"index": self.add("textures", texture)}
            extras = {"texture_3d": number, "format": info["format"], "surface": surface}
            if info["frames"] > 1:
                extras |= {"frames": info["frames"], "frame": batch.frame >> 2, "frame_delay": info["frame_delay"]}
        if batch.flags & VERTEX_ALPHA or blended and translucency == 2:
            material["alphaMode"] = "BLEND"
            name += "_blend"
        elif blended and translucency:
            material["alphaMode"] = "MASK"
            name += "_mask"
        if double_sided:
            material["doubleSided"] = True
            name += "_2sided"
        if shaded:
            name += "_lit"
        else:
            material["extensions"] = {"KHR_materials_unlit": {}}
            self.doc["extensionsUsed"] = ["KHR_materials_unlit"]
        for flag, label in FLAG_NAMES.items():
            if batch.flags & flag and flag in (DECAL, WATER, ENVMAP):
                name += "_" + label
                extras[label] = True
        return self.add("materials", {"name": name, **material, "extras": extras})

    def meshes(self, mesh, refs, name, shaded=False, frames=None, racer=False, skip=()):
        """Add a mesh; returns (index for the visible batches or None, index for the hidden ones or None)."""
        normal = normals(mesh) if shaded else {}
        corner, source, uvs = {}, [], array("f")
        parts = {False: [], True: []}
        for number, b in enumerate(mesh.batches):
            lit = shaded and b.group != STORED_COLOURS
            width = height = 32
            if b.texture != NO_TEXTURE:
                info = self.textures.get(refs[b.texture][0], b)[1]
                width, height = info["width"] * 32, info["height"] * 32      # UVs have 5 fraction bits
            indices = {False: array("H"), True: array("H")}
            for flags, i, j, k, *uv in mesh.triangles[b.triangle:b.triangle_end]:
                target = indices[bool(flags & DRAW_BACK)]
                for n, vertex in enumerate((i, j, k)):
                    key = b.vertex + vertex, uv[n * 2], uv[n * 2 + 1]
                    if key not in corner:
                        corner[key] = len(source)
                        source.append((key[0], lit))
                        uvs.append(key[1] / width)
                        uvs.append(1 - key[2] / height)     # images are stored bottom row first
                    target.append(corner[key])
            for double_sided, values in indices.items():
                if not values:
                    continue
                extras = {"batch": number, "flags": f"{b.flags:#x}"}
                extras |= {label: True for flag, label in FLAG_NAMES.items() if b.flags & flag}
                if racer and b.head < b.vertex_end - b.vertex:
                    extras["head"] = "part" if b.head > 0 else "all"
                if number in skip:
                    extras["never_drawn"] = True
                parts[bool(b.flags & HIDDEN)].append((values, self.material(b, refs, double_sided, lit), lit, extras))
        if not source:
            return None, None
        vertices = [mesh.vertices[v] for v, _ in source]
        attributes = {
            "POSITION": self.accessor(array("f", [x for v in vertices for x in v[:3]]), "VEC3", limits=True),
            "TEXCOORD_0": self.accessor(uvs, "VEC2"),
            "COLOR_0": self.accessor(array("H", [x for v, (_, lit) in zip(vertices, source) for x in (
                (65535,) * 4 if lit else (*(TO_LINEAR[c] for c in v[3:6]), v[6] * 257))]), "VEC4", USHORT)}
        if normal:
            facing = self.accessor(array("f", [x for v, _ in source for x in normal.get(v, (0, 1, 0))]), "VEC3")
        targets = [{"POSITION": self.accessor(array("f", [x for v, _ in source for x in f[v]]), "VEC3", limits=True)}
                   for f in frames or ()]
        out = []
        for hidden, rows in parts.items():
            primitives = []
            for values, material, lit, extras in rows:
                p = {"attributes": attributes | ({"NORMAL": facing} if lit else {}), "material": material,
                     "indices": self.accessor(values, "SCALAR", USHORT, 34963), "extras": extras}
                primitives.append(p | ({"targets": targets} if targets and not hidden else {}))
            if primitives:
                self.doc.setdefault("meshes", []).append({"name": name + "_hidden" * hidden, "primitives": primitives})
            out.append(len(self.doc["meshes"]) - 1 if primitives else None)
        return out

    def hidden(self, nodes):
        """Batches the game never draws go to a second scene, so that viewers do not show them by default."""
        if nodes:
            self.doc["scenes"].append({"name": "hidden", "nodes": []})
            root = self.node(name="hidden")
            for name, mesh in nodes:
                self.node(root, name=name, mesh=mesh)

    def glb(self):
        self.binary += bytes(-len(self.binary) % 4)
        self.doc["buffers"] = [{"byteLength": len(self.binary)}]
        text = json.dumps(self.doc, separators=(",", ":"), ensure_ascii=False).encode()
        text += b" " * (-len(text) % 4)
        return b"".join((struct.pack("<3I", 0x46546C67, 2, 28 + len(text) + len(self.binary)),
                         struct.pack("<2I", len(text), 0x4E4F534A), text,
                         struct.pack("<2I", len(self.binary), 0x004E4942), self.binary))


# ---------------------------------------------------------------- export

class Exporter:
    def __init__(self, version):
        self.assets = A.Assets(version)
        self.textures = Textures(self.assets)
        self.levels = self.assets.entries("level_models")
        self.objects = self.assets.entries("object_models")
        self.animations = self.assets.entries("animations")
        # First animation of every model, plus the end. The table is padded, hence the cut.
        self.first_animation = unpack(f"{len(self.objects) + 1}h", self.assets["animation_ids"])
        self.level_users, self.object_users, self.menu_users = {}, {}, {}
        for i, (data, name) in enumerate(zip(self.assets.entries("level_headers"), A.level_names(self.assets))):
            self.level_users.setdefault(A.level_header(data)["model"], []).append({"level": i, "name": name["en"]})
        for i, data in enumerate(self.assets.entries("object_headers")):
            header = A.object_header(data)
            if header["model_type"] == 0:
                for slot, model in enumerate(header["models"]):
                    self.object_users.setdefault(model, []).append(
                        {"object": i, "name": header["name"], "slot": slot, "scale": header["scale"],
                         "behaviour": header["behaviour"]})
        ids = self.assets["menu_element_ids"]
        for slot, value in enumerate(unpack(f"{len(ids) // 2}H", ids)):
            if value == 0xFFFF:
                break
            if value < 0x4000:      # the two top bits select object, sprite or texture instead
                self.menu_users.setdefault(value, []).append(slot)

    def level_name(self, number):
        users = self.level_users.get(number)
        return f"{number:02}_{A.slug(users[0]['name'])}" if users else f"unreferenced_{number:02}"

    def object_name(self, number):
        if number in self.object_users:
            return f"{number:03}_{A.slug(self.object_users[number][0]['name'])}"
        if number in self.menu_users:
            return f"{number:03}_menu_item_{self.menu_users[number][0]:02}"
        return f"unreferenced_{number:03}"

    def level(self, number):
        model = LevelModel(self.levels[number])
        gltf = Gltf(self.textures, {"level_model": number, "used_by": self.level_users.get(number, []),
                                    "minimap": model.minimap})
        root, hidden = gltf.node(name=self.level_name(number)), []
        for i, mesh in enumerate(model.segments):
            skip = [n for n, b in enumerate(mesh.batches) if not b.flags & HIDDEN and
                    (n < model.opaque[i]) != self.first_pass(b, model.textures)]
            shown, unseen = gltf.meshes(mesh, model.textures, f"segment_{i:03}", skip=skip)
            box = model.boxes[i]
            node = {"name": f"segment_{i:03}", "extras": {"box_min": box[:3], "box_max": box[3:]}}
            gltf.node(root, **node, **({"mesh": shown} if shown is not None else {}))
            if unseen is not None:
                hidden.append((f"segment_{i:03}_hidden", unseen))
        gltf.hidden(hidden)
        return gltf

    def first_pass(self, batch, refs):
        """True if render_level_segment draws the batch with the opaque ones. The segment also says how many
        batches from the start belong to that pass; a batch for which the two disagree is never drawn."""
        semi = False
        if batch.texture != NO_TEXTURE:
            entry = self.textures.entries[refs[batch.texture][0]]
            fmt, mode = entry[2] & 15, entry[2] >> 4
            semi = fmt in (4, 5, 6) or fmt < 2 and mode in (0, 2)
        return bool(not semi and not batch.flags & WATER or batch.flags & DECAL)

    def object(self, number):
        model, users = ObjectModel(self.objects[number]), self.object_users.get(number, [])
        first, last = self.first_animation[number:number + 2]
        extras = {"object_model": number, "used_by": users, "radius": round(model.radius, 3)}
        if number in self.menu_users:
            extras["menu_items"] = self.menu_users[number]
        if model.spheres:
            extras["hit_spheres"] = [{"position": model.mesh.vertices[v][:3], "radius": size * 50 / 64}
                                     for v, size in model.spheres]
        gltf, frames, clips = Gltf(self.textures, extras), [], []
        for n in range(first, last):
            keys, heads = animation(self.animations[n], model.animated_count)
            clips.append((n, len(frames), heads))
            for key in keys:
                own = [(0, 0, 0) if slot < 0 else (key[slot * 3], key[slot * 3 + 1], key[slot * 3 + 2])
                       for slot in model.animated]
                frames.append(own)
        behaviours = {u["behaviour"] for u in users}
        shaded = bool(behaviours & SHADED) or not users and number not in self.menu_users
        name = self.object_name(number)
        shown, unseen = gltf.meshes(model.mesh, model.textures, name, shaded, frames, RACER in behaviours)
        root = gltf.node(name=name, **({"mesh": shown} if shown is not None else {}))
        for i, vertex in enumerate(model.attach_points):
            gltf.node(root, name=f"attach_{i}", translation=model.mesh.vertices[vertex][:3])
        if clips and shown is not None:
            self.clips(gltf, root, shown, clips, len(frames))
        gltf.hidden([(f"{name}_hidden", unseen)] if unseen is not None else [])
        return gltf

    @staticmethod
    def clips(gltf, node, mesh, clips, total):
        """One morph target per keyframe; an animation moves the weight from one target to the next."""
        names = [f"anim{i:02}_key{k:02}" for i, (_, _, heads) in enumerate(clips) for k in range(len(heads))]
        gltf.doc["meshes"][mesh] |= {"weights": [0] * total, "extras": {"targetNames": names}}
        out = gltf.doc["animations"] = []
        for i, (bank, start, heads) in enumerate(clips):
            weights = array("f", bytes(4 * total * len(heads)))
            for k in range(len(heads)):
                weights[k * total + start + k] = 1
            times = array("f", [k * SECONDS_PER_KEYFRAME for k in range(len(heads))])
            sampler = {"input": gltf.accessor(times, "SCALAR", target=None, limits=True),
                       "output": gltf.accessor(weights, "SCALAR", target=None), "interpolation": "LINEAR"}
            out.append({"name": f"anim{i:02}", "samplers": [sampler], "extras": {"animation": bank, "head": heads},
                        "channels": [{"sampler": 0, "target": {"node": node, "path": "weights"}}]})


def summary(name, gltf):
    doc = gltf.doc
    count = lambda scene: sum(doc["accessors"][p["indices"]]["count"] // 3 for m in doc.get("meshes", [])
                              if m["name"].endswith("_hidden") == scene for p in m["primitives"])
    return {"file": f"{name}.glb", "triangles": count(False), "hidden_triangles": count(True),
            "textures": len(doc.get("textures", [])), "animations": len(doc.get("animations", [])),
            **doc["scenes"][0]["extras"]}


def cmd_extract(version, levels, objects, number):
    start, exporter = time.time(), Exporter(version)
    for wanted, folder, count, build, name in (
            (levels, "levels", len(exporter.levels), exporter.level, exporter.level_name),
            (objects, "objects", len(exporter.objects), exporter.object, exporter.object_name)):
        if not wanted:
            continue
        base = A.ROOT / "assets" / version / "models" / folder
        if number is None:
            shutil.rmtree(base, ignore_errors=True)
        elif not 0 <= number < count:
            raise SystemExit(f"{version} has {folder} 0 to {count - 1}")
        base.mkdir(parents=True, exist_ok=True)
        index = []
        for i in range(count) if number is None else [number]:
            gltf = build(i)
            (base / f"{name(i)}.glb").write_bytes(gltf.glb())
            index.append(summary(name(i), gltf))
        if number is None:
            (base / "index.json").write_text(json.dumps(index, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
        size = sum(p.stat().st_size for p in base.glob("*.glb"))
        print(f"{version}: {len(index)} {folder} in {base.relative_to(A.ROOT)} ({size / 1e6:.1f} MB there), "
              f"{time.time() - start:.1f} s")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["extract"])
    parser.add_argument("version", choices=list(VERSIONS))
    parser.add_argument("--levels", action="store_true", help="only the level models")
    parser.add_argument("--objects", action="store_true", help="only the object models")
    parser.add_argument("--id", type=int, metavar="N", help="only entry N of the bank")
    args = parser.parse_args()
    both = args.levels == args.objects
    cmd_extract(args.version, args.levels or both, args.objects or both, args.id)


if __name__ == "__main__":
    main()
