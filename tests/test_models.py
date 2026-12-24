"""Run with: .venv/bin/python -m unittest discover tests"""
import json
import math
import struct
import sys
import unittest
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import assets
import models
from versions import VERSIONS

SIZES = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def parse(glb):
    """Split a .glb, checking the container on the way."""
    magic, version, length, json_size, json_tag = struct.unpack_from("<5I", glb)
    assert (magic, version, length, json_tag) == (0x46546C67, 2, len(glb), 0x4E4F534A) and json_size % 4 == 0
    size, tag = struct.unpack_from("<2I", glb, 20 + json_size)
    assert tag == 0x004E4942 and size % 4 == 0 and 28 + json_size + size == length
    return json.loads(glb[20:20 + json_size]), glb[28 + json_size:]


def check(glb):
    """Raise AssertionError unless every reference, bound and value in the file is valid. Returns (doc, read)."""
    doc, binary = parse(glb)
    cache = {}
    assert doc["buffers"] == [{"byteLength": len(binary)}]
    for v in doc["bufferViews"]:
        assert v["byteLength"] > 0 and v["byteOffset"] % 4 == 0
        assert v["byteOffset"] + v["byteLength"] <= len(binary)

    def read(index):
        if index not in cache:
            a = doc["accessors"][index]
            code, width = {5126: ("f", 4), 5123: ("H", 2)}[a["componentType"]]
            view, count, size = doc["bufferViews"][a["bufferView"]], a["count"], SIZES[a["type"]]
            assert count > 0 and count * size * width <= view["byteLength"]
            values = array(code, binary[view["byteOffset"]:view["byteOffset"] + count * size * width])
            if sys.byteorder == "big":
                values.byteswap()
            assert code == "H" or all(map(math.isfinite, values))
            if "min" in a:
                assert a["min"] == [min(values[i::size]) for i in range(size)]
                assert a["max"] == [max(values[i::size]) for i in range(size)]
            cache[index] = a["count"], values
        return cache[index]

    for image in doc.get("images", []):
        view = doc["bufferViews"][image["bufferView"]]
        data = binary[view["byteOffset"]:view["byteOffset"] + view["byteLength"]]
        assert data[:8] == b"\x89PNG\r\n\x1a\n" and data[-8:-4] == b"IEND"
        assert all(0 < x <= 128 for x in struct.unpack_from(">2I", data, 16))
    for texture in doc.get("textures", []):
        assert texture["source"] < len(doc["images"]) and texture["sampler"] < len(doc["samplers"])
    for m in doc.get("materials", []):
        texture = m["pbrMetallicRoughness"].get("baseColorTexture")
        assert texture is None or texture["index"] < len(doc["textures"])
        assert m.get("alphaMode", "OPAQUE") in ("OPAQUE", "MASK", "BLEND")
    for mesh in doc.get("meshes", []):
        targets = len(mesh.get("weights", []))
        for p in mesh["primitives"]:
            attributes = p["attributes"]
            count = {read(a)[0] for a in attributes.values()}
            assert len(count) == 1 and "min" in doc["accessors"][attributes["POSITION"]]
            indices = read(p["indices"])[1]
            assert len(indices) % 3 == 0 and max(indices) < count.pop()
            assert p["material"] < len(doc["materials"]) and len(p.get("targets", [])) == targets
            for t in p.get("targets", []):
                assert read(t["POSITION"])[0] == read(attributes["POSITION"])[0]
            if "NORMAL" in attributes:
                n = read(attributes["NORMAL"])[1]
                assert all(abs(x * x + y * y + z * z - 1) < 1e-3 for x, y, z in zip(n[::3], n[1::3], n[2::3]))
    children = [c for n in doc["nodes"] for c in n.get("children", [])]
    roots = [n for s in doc["scenes"] for n in s["nodes"]]
    assert sorted(children + roots) == list(range(len(doc["nodes"])))      # one tree per scene, nothing shared
    assert all(n.get("mesh", 0) < len(doc.get("meshes", [0])) for n in doc["nodes"])
    for a in doc.get("animations", []):
        sampler, = a["samplers"]
        keys, times = read(sampler["input"])
        weights = len(doc["meshes"][doc["nodes"][a["channels"][0]["target"]["node"]]["mesh"]]["weights"])
        assert list(times) == sorted(set(times)) and read(sampler["output"])[0] == keys * weights
        assert len(a["extras"]["head"]) == keys
    return doc, read


def triangles(doc, hidden):
    return sum(doc["accessors"][p["indices"]]["count"] // 3 for m in doc.get("meshes", [])
               if m["name"].endswith("_hidden") == hidden for p in m["primitives"])


class Synthetic(unittest.TestCase):
    def mesh(self, group=0, flags=0):
        vertices = b"".join(struct.pack(">3h4B", *p, 255, 0, 1, 255) for p in ((0, 0, 0), (8, 0, 0), (0, 8, 0)))
        triangle = struct.pack(">4B6h", 0x40, 0, 1, 2, 0, 0, 32, 0, 0, 32)
        batches = struct.pack(">BbhhBBI", 0xFF, 3, 0, 0, group, 0, flags) + struct.pack(">BbhhBBI", 0, 0, 3, 1, 0, 0, 0)
        return models.Mesh(vertices + triangle + batches, 0, 30, 46, (3, 1, 1))

    def test_normals(self):
        self.assertEqual(set(models.normals(self.mesh()).values()), {(0, 0, 1)})
        self.assertEqual(models.normals(self.mesh(0xFF)), {})
        self.assertEqual(len(models.normals(self.mesh(0xFF, models.ENVMAP))), 3)

    def test_export(self):
        for flags, scene in ((0, 0), (models.HIDDEN, 1)):
            gltf = models.Gltf(None, {})
            meshes = gltf.meshes(self.mesh(0xFF, flags), [], "m")
            self.assertIsNone(meshes[1 - scene])
            gltf.node(name="m", mesh=meshes[scene])
            doc, read = check(gltf.glb())
            p, = doc["meshes"][0]["primitives"]
            self.assertTrue(doc["materials"][0]["doubleSided"])
            self.assertEqual(list(read(p["indices"])[1]), [0, 1, 2])
            self.assertEqual(list(read(p["attributes"]["TEXCOORD_0"])[1]), [0, 1, 1, 1, 0, 0])
            self.assertEqual(list(read(p["attributes"]["COLOR_0"])[1][:4]), [65535, 0, models.TO_LINEAR[1], 65535])

    def test_animation(self):
        data = struct.pack(">I", 3) + struct.pack(">6h", 1, 2, 3, 0, 0, 4) + struct.pack(">3h", 100, -100, 5)
        for step in ((1, -1, 0), (-128, 127, 2)):
            data += struct.pack(">6h", 5, 6, 7, 0, 0, 8) + struct.pack(">3b", *step)
        frames, heads = models.animation(data + b"\0" * 5, 1)
        self.assertEqual(frames, [[100, -100, 5], [101, -101, 5], [-27, 26, 7]])
        self.assertEqual(heads, [(1, 2, 3, 4), (5, 6, 7, 8), (5, 6, 7, 8)])

    def test_wrap(self):
        self.assertEqual([models.wrap(n, 0) for n in (32, 64, 40, 128)],
                         [models.REPEAT, models.REPEAT, models.CLAMP, models.CLAMP])
        self.assertEqual(models.wrap(32, 0x40), models.CLAMP)


class Rom(unittest.TestCase):
    def test_every_version(self):
        for n, version in enumerate(VERSIONS):
            with self.subTest(version):
                if not (ROOT / "baseroms" / f"{version}.z64").exists():
                    self.skipTest(f"no {version} ROM")
                self.check(models.Exporter(version), n)

    def check(self, ex, offset):
        self.assertEqual((len(ex.levels), len(ex.objects), len(ex.animations)), (55, 390, 470))
        free = [i for i in range(55) if i not in ex.level_users]
        self.assertEqual(free, [10, 43, 44, 45])
        self.assertEqual(ex.level_name(10), "unreferenced_10")
        self.assertEqual(ex.level_name(5), "05_ancient_lake")
        self.assertEqual(ex.object_name(19), "019_diddycar")
        self.assertEqual(max(ex.first_animation), len(ex.animations))
        self.sizes(ex)
        for i in sorted({5, 18, *free, *range(offset, 55, 11)}):
            model = models.LevelModel(ex.levels[i])
            doc, _ = check(ex.level(i).glb())
            batches = [b for s in model.segments for b in s.batches]
            for hidden in (False, True):
                self.assertEqual(triangles(doc, hidden), sum(
                    b.triangle_end - b.triangle for b in batches if bool(b.flags & models.HIDDEN) == hidden))
            self.assertEqual(sum(n["name"].startswith("segment") and "extras" in n for n in doc["nodes"]),
                             len(model.segments))
        for i in {19, 208, *range(offset, 390, 13)}:
            mesh = models.ObjectModel(ex.objects[i]).mesh
            doc, _ = check(ex.object(i).glb())
            self.assertEqual(triangles(doc, False) + triangles(doc, True), len(mesh.triangles))
            first, last = ex.first_animation[i:i + 2]
            self.assertEqual(len(doc.get("animations", [])), last - first)

    def sizes(self, ex):
        """The layout described in docs/formats_models.md, over the whole banks."""
        for data in ex.levels:
            model = models.LevelModel(data)
            self.assertEqual(unpack_bounds(model), model.bounds)
            for mesh in model.segments:
                self.ranges(mesh, model.textures, ex)
        for i, data in enumerate(ex.objects):
            model = models.ObjectModel(data)
            self.ranges(model.mesh, model.textures, ex)
            self.assertAlmostEqual(model.radius, max(math.hypot(*v[:3]) for v in model.mesh.vertices), delta=0.01)
            self.assertLess(max(model.animated), max(model.animated_count, 1))
            for entry in ex.animations[ex.first_animation[i]:ex.first_animation[i + 1]]:
                n = model.animated_count
                size = 4 + 12 + 6 * n + (assets.unpack("I", entry)[0] - 1) * (12 + 3 * n)
                self.assertEqual(len(entry), (size + 15) & ~15)

    def ranges(self, mesh, textures, ex):
        self.assertEqual(mesh.batches[0].vertex + mesh.batches[0].triangle, 0)
        self.assertEqual((mesh.batches[-1].vertex_end, mesh.batches[-1].triangle_end),
                         (len(mesh.vertices), len(mesh.triangles)))
        self.assertTrue(all(t < len(ex.textures.entries) for t, _ in textures))
        for b in mesh.batches:
            self.assertTrue(0 < b.vertex_end - b.vertex <= 24 and 0 < b.triangle_end - b.triangle <= 16)
            self.assertTrue(b.texture == models.NO_TEXTURE or b.texture < len(textures))
            for t in mesh.triangles[b.triangle:b.triangle_end]:
                self.assertLess(max(t[1:4]), b.vertex_end - b.vertex)


def unpack_bounds(model):
    axes = list(zip(*(v[:3] for s in model.segments for v in s.vertices)))
    return tuple(f(axis) for axis in axes for f in (min, max))


if __name__ == "__main__":
    unittest.main()
