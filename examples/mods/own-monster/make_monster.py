#!/usr/bin/env python3
"""Makes monster.glb: a small dragon with a skeleton and six clips, all of it worked out here, so the example has nothing of the
game's or of anybody else's in it. It is also what the port's live test and measurements use, with more triangles:

    python3 make_monster.py [monster.glb] [--triangles 6000] [--texture 128]

The monster.glb beside this file is a smaller one: --triangles 3000 --texture 64.

It is what Blender writes with File > Export > glTF 2.0 (.glb): metres, y up, the front towards +z. The names of the clips say
when the battle plays them (notes/modding.md, "Models of any size")."""
import argparse
import json
import math
import random
import struct
import zlib

# A bone: its parent and where its joint is as the monster rests.
BONES = {
    "hips": (None, (0, 1.05, -0.1)), "chest": ("hips", (0, 1.15, 0.45)), "neck": ("chest", (0, 1.45, 0.8)), "head": ("neck", (0, 1.95, 1.05)),
    "tail1": ("hips", (0, 1.0, -0.6)), "tail2": ("tail1", (0, 0.85, -1.15)), "tail3": ("tail2", (0, 0.75, -1.7)),
    **{f"{name}{side}": (parent if joint == 0 else f"{name[:-1]}1{side}", (x * sign, y, z))
       for side, sign in (("L", 1), ("R", -1))
       for name, parent, joint, x, y, z in (
           ("front1", "chest", 0, 0.32, 0.95, 0.5), ("front2", "chest", 1, 0.36, 0.5, 0.55),
           ("back1", "hips", 0, 0.34, 0.95, -0.25), ("back2", "hips", 1, 0.4, 0.5, -0.2),
           ("wing1", "chest", 0, 0.2, 1.4, 0.3), ("wing2", "chest", 1, 1.05, 2.0, 0.1))},
}
NAMES = list(BONES)


def png(side, pixel):
    rows = b"".join(b"\0" + bytes(max(0, min(255, int(c))) for x in range(side) for c in pixel(x, y)) for y in range(side))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def scales(side, color):
    grain = random.Random(7)

    def pixel(x, y):
        size = side / 8
        row = int(y / size)
        dx, dy = (x + (row % 2) * size / 2) % size / size - 0.5, y % size / size
        edge = max(0.0, 1 - 2.2 * math.hypot(dx, dy * 0.8))
        return [c * (0.55 + 0.6 * edge) + grain.randint(-5, 5) for c in color]
    return pixel


class Mesh:
    def __init__(self):
        self.places, self.uvs, self.joints, self.weights, self.triangles = [], [], [], [], []

    def vertex(self, place, uv, holds):
        self.places.append(place)
        self.uvs.append(uv)
        holds = (sorted(holds, key=lambda h: -h[1]) + [("hips", 0)] * 4)[:4]
        total = sum(w for _, w in holds)
        self.joints.append([NAMES.index(b) for b, _ in holds])
        self.weights.append([w / total for _, w in holds])
        return len(self.places) - 1

    def tube(self, path, rings, sides, repeat=3):
        """Round `path`: places with a width, a height and the bone each hangs on, closed at both ends."""
        def at(t):
            t *= len(path) - 1
            i = min(int(t), len(path) - 2)
            f = t - i
            a, b = path[i], path[i + 1]
            s = f * f * (3 - 2 * f)
            place = [p + (q - p) * f for p, q in zip(a[0], b[0])]
            return place, a[1] + (b[1] - a[1]) * s, a[2] + (b[2] - a[2]) * s, [(a[3], 1 - s), (b[3], s)] if a[3] != b[3] else [(a[3], 1)]
        first = len(self.places)
        for r in range(rings + 1):
            t = r / rings
            place, wide, high, holds = at(t)
            ahead, behind = at(min(1, t + 0.01))[0], at(max(0, t - 0.01))[0]
            way = [p - q for p, q in zip(ahead, behind)]
            length = math.sqrt(sum(c * c for c in way)) or 1
            way = [c / length for c in way]
            side = [way[2], 0, -way[0]] if abs(way[1]) < 0.95 else [1, 0, 0]
            length = math.sqrt(sum(c * c for c in side))
            side = [c / length for c in side]
            up = [way[1] * side[2] - way[2] * side[1], way[2] * side[0] - way[0] * side[2], way[0] * side[1] - way[1] * side[0]]
            end = 0.02 if r in (0, rings) else 1
            for s in range(sides + 1):
                angle = 2 * math.pi * s / sides
                x, y = math.cos(angle) * wide * end, math.sin(angle) * high * end
                self.vertex([p + side[k] * x + up[k] * y for k, p in enumerate(place)], (repeat * s / sides, 4 * repeat * t), holds)
        for r in range(rings):
            for s in range(sides):
                a = first + r * (sides + 1) + s
                b = a + sides + 1
                self.triangles += [(a, a + 1, b), (a + 1, b + 1, b)]

    def sheet(self, corners, steps):
        """A wing's skin between three lines from its shoulder: `corners` have a place and what they hang on."""
        shoulder, tip, back = corners
        first = {}
        for i in range(steps + 1):
            for j in range(steps + 1 - i):
                f, g = i / steps, j / steps
                h = 1 - f - g
                sag = 0.25 * f * g * 4
                place = [h * a + f * b + g * c for a, b, c in zip(shoulder[0], tip[0], back[0])]
                place[1] -= sag
                holds = {}
                for w, corner in ((h, shoulder), (f, tip), (g, back)):
                    holds[corner[1]] = holds.get(corner[1], 0) + w
                first[i, j] = self.vertex(place, (4 * f, 4 * g), [(b, w) for b, w in holds.items() if w > 0])
        for i in range(steps):
            for j in range(steps - i):
                self.triangles.append((first[i, j], first[i + 1, j], first[i, j + 1]))
                if i + j < steps - 1:
                    self.triangles.append((first[i + 1, j], first[i + 1, j + 1], first[i, j + 1]))


def turn(axis, degrees):
    half = math.radians(degrees) / 2
    return [axis[0] * math.sin(half), axis[1] * math.sin(half), axis[2] * math.sin(half), math.cos(half)]


X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)


def clips():
    """Each clip: its length and, for some bones, the rotation (and for the hips the move) at a share of it."""
    def wave(t, size, more=0.0):
        return size * math.sin(2 * math.pi * (t + more))

    def hump(t):
        return math.sin(math.pi * t) ** 2

    both = lambda name, f: {name + "L": f(1), name + "R": f(-1)}
    return {
        "Rest": (2.0, {
            "neck": lambda t: turn(X, wave(t, 4)), "head": lambda t: turn(Y, wave(t, 8, 0.2)), "tail1": lambda t: turn(Y, wave(t, 10)),
            "tail2": lambda t: turn(Y, wave(t, 14, -0.12)), "tail3": lambda t: turn(Y, wave(t, 18, -0.24)),
            **both("wing1", lambda s: lambda t: turn(Z, s * wave(t, 12))), **both("wing2", lambda s: lambda t: turn(Z, s * wave(t, 14, -0.15)))},
            lambda t: (0, 0.03 * math.sin(2 * math.pi * t), 0)),
        "Attack1": (1.2, {
            "neck": lambda t: turn(X, -35 * hump(min(1, t * 2)) + 45 * hump(max(0, t * 2 - 1))), "head": lambda t: turn(X, 25 * hump(t)),
            "hips": lambda t: turn(X, 12 * hump(t)), "tail1": lambda t: turn(X, 25 * hump(t)),
            **both("wing1", lambda s: lambda t: turn(Z, s * 45 * hump(t)))}, lambda t: (0, -0.15 * hump(t), 0.9 * hump(t))),
        "Attack2": (1.4, {
            "hips": lambda t: turn(Y, 360 * t * t * (3 - 2 * t)), "tail1": lambda t: turn(Y, -40 * hump(t)), "tail2": lambda t: turn(Y, -40 * hump(t)),
            **both("wing1", lambda s: lambda t: turn(Z, -s * 30 * hump(t)))}, lambda t: (0, 0.5 * hump(t), 0)),
        "Hit": (0.7, {
            "neck": lambda t: turn(X, -40 * hump(t)), "hips": lambda t: turn(X, -14 * hump(t)), "head": lambda t: turn(Z, wave(3 * t, 14) * (1 - t))},
            lambda t: (0, 0, -0.35 * hump(t))),
        "Guard": (0.9, {
            "neck": lambda t: turn(X, 30 * hump(t)), **both("wing1", lambda s: lambda t: turn(Y, -s * 60 * hump(t)))}, lambda t: (0, -0.2 * hump(t), 0)),
        "Defeat": (1.5, {
            "hips": lambda t: turn(Z, 85 * t * t), "neck": lambda t: turn(X, 50 * t), "tail1": lambda t: turn(X, -25 * t),
            **both("wing1", lambda s: lambda t: turn(Z, -s * 50 * t))}, lambda t: (0, -0.7 * t * t, 0)),
    }


def body(n):
    mesh = Mesh()
    r = lambda k: max(3, round(k * n))
    B = lambda name: BONES[name][1]
    mesh.tube([(B("tail3")[:2] + (-2.1,), 0.02, 0.02, "tail3"), (B("tail3"), 0.07, 0.07, "tail3"), (B("tail2"), 0.13, 0.13, "tail2"),
               (B("tail1"), 0.22, 0.22, "tail1"), (B("hips"), 0.36, 0.36, "hips"), (B("chest"), 0.38, 0.42, "chest"), (B("neck"), 0.2, 0.22, "neck"),
               ((0, 1.8, 1.0), 0.16, 0.16, "neck"), (B("head"), 0.2, 0.17, "head"), ((0, 1.9, 1.45), 0.1, 0.07, "head")], r(26), r(12))
    for side in "LR":
        for name in ("front", "back"):
            hip, knee = B(f"{name}1{side}"), B(f"{name}2{side}")
            mesh.tube([(hip, 0.17, 0.17, f"{name}1{side}"), (knee, 0.1, 0.1, f"{name}2{side}"), ((knee[0], 0.08, knee[2]), 0.09, 0.09, f"{name}2{side}"),
                       ((knee[0], 0.05, knee[2] + 0.2), 0.08, 0.05, f"{name}2{side}")], r(7), r(7), 1)
        shoulder, bend = B(f"wing1{side}"), B(f"wing2{side}")
        tip = (bend[0] * 1.95, bend[1] - 0.1, bend[2] - 0.35)
        mesh.tube([(shoulder, 0.07, 0.07, f"wing1{side}"), (bend, 0.05, 0.05, f"wing2{side}"), (tip, 0.02, 0.02, f"wing2{side}")], r(8), r(5), 1)
    return mesh


def wings(n):
    mesh = Mesh()
    for side in "LR":
        shoulder, bend = BONES[f"wing1{side}"][1], BONES[f"wing2{side}"][1]
        tip = (bend[0] * 1.95, bend[1] - 0.1, bend[2] - 0.35)
        back, first, second = (shoulder[0], shoulder[1] - 0.15, shoulder[2] - 0.9), f"wing1{side}", f"wing2{side}"
        middle = (bend[0] * 0.95, bend[1] - 0.75, bend[2] - 0.75)
        for corners in (((shoulder, first), (bend, second), (back, first)), ((bend, second), (middle, second), (back, first)), ((bend, second), (tip, second), (middle, second))):
            mesh.sheet(corners, max(2, round(5 * n)))
    return mesh


def horn():
    """Of an object of its own that hangs on the head's bone: it has no skeleton, and a clip moves it all the same."""
    places, triangles = [], []
    for x in (-0.12, 0.12):
        first = len(places)
        places += [(x + 0.045 * math.cos(a * math.pi / 3), 0.08, 0.045 * math.sin(a * math.pi / 3)) for a in range(6)] + [(x * 1.6, 0.42, -0.2)]
        triangles += [(first + (a + 1) % 6, first + a, first + 6) for a in range(6)]
    return places, triangles


def write(path, triangles, side):
    n = 1.0
    while True:
        meshes = [body(n), wings(n)]
        if sum(len(m.triangles) for m in meshes) + 12 >= triangles:
            break
        n *= 1.03
    data, views, accessors = bytearray(), [], []

    def view(raw):
        while len(data) % 4:
            data.append(0)
        views.append({"buffer": 0, "byteOffset": len(data), "byteLength": len(raw)})
        data.extend(raw)
        return len(views) - 1

    def accessor(rows, code, kind, component, bounds=False):
        flat = [v for row in rows for v in row]
        entry = {"bufferView": view(struct.pack(f"<{len(flat)}{code}", *flat)), "componentType": component, "count": len(rows), "type": kind}
        if bounds:
            entry["min"], entry["max"] = [min(c) for c in zip(*rows)], [max(c) for c in zip(*rows)]
        accessors.append(entry)
        return len(accessors) - 1

    primitives = []
    for material, mesh in enumerate(meshes):
        primitives.append({"attributes": {
            "POSITION": accessor(mesh.places, "f", "VEC3", 5126, True), "TEXCOORD_0": accessor(mesh.uvs, "f", "VEC2", 5126),
            "JOINTS_0": accessor(mesh.joints, "B", "VEC4", 5121), "WEIGHTS_0": accessor(mesh.weights, "f", "VEC4", 5126)},
            "indices": accessor([(i,) for t in mesh.triangles for i in t], "I", "SCALAR", 5125), "material": material})
    places, corners = horn()
    horns = {"attributes": {"POSITION": accessor(places, "f", "VEC3", 5126, True)}, "indices": accessor([(i,) for t in corners for i in t], "H", "SCALAR", 5123), "material": 2}
    nodes = []
    for name in NAMES:
        parent, at = BONES[name]
        above = BONES[parent][1] if parent else (0, 0, 0)
        nodes.append({"name": name, "translation": [a - b for a, b in zip(at, above)], "children": [NAMES.index(c) for c in NAMES if BONES[c][0] == name]})
    nodes[NAMES.index("head")]["children"].append(len(nodes))
    nodes.append({"name": "horns", "mesh": 1})
    for node in nodes:
        if not node.get("children", True):
            del node["children"]
    binds = accessor([[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, *(-c for c in BONES[name][1]), 1] for name in NAMES], "f", "MAT4", 5126)
    animations = []
    for name, (length, turns, move) in clips().items():
        count = max(2, round(length * 30))
        times = accessor([(length * i / count,) for i in range(count + 1)], "f", "SCALAR", 5126, True)
        rows = [(NAMES.index(bone), "rotation", [f(i / count) for i in range(count + 1)], "VEC4") for bone, f in turns.items()]
        rows.append((0, "translation", [[a + b for a, b in zip(BONES["hips"][1], move(i / count))] for i in range(count + 1)], "VEC3"))
        animations.append({"name": f"Dragon|{name}", "samplers": [{"input": times, "output": accessor(keys, "f", kind, 5126), "interpolation": "LINEAR"} for _, _, keys, kind in rows],
                           "channels": [{"sampler": i, "target": {"node": node, "path": what}} for i, (node, what, _, _) in enumerate(rows)]})
    images = [png(side, scales(side, color)) for color in ((70, 150, 90), (200, 120, 50))]
    root = {
        "asset": {"version": "2.0", "generator": "make_monster.py"}, "scene": 0, "scenes": [{"nodes": [0, len(nodes)]}],
        "nodes": nodes + [{"name": "dragon", "mesh": 0, "skin": 0}],
        "meshes": [{"name": "dragon", "primitives": primitives}, {"name": "horns", "primitives": [horns]}],
        "skins": [{"name": "bones", "joints": list(range(len(NAMES))), "inverseBindMatrices": binds, "skeleton": 0}], "animations": animations,
        "materials": [{"name": "scales", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}},
                      {"name": "wings", "pbrMetallicRoughness": {"baseColorTexture": {"index": 1}}, "doubleSided": True},
                      {"name": "horn", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.75, 0.6, 1]}}],
        "textures": [{"source": 0, "sampler": 0}, {"source": 1, "sampler": 0}], "samplers": [{"magFilter": 9729, "minFilter": 9987}],
        "images": [{"mimeType": "image/png", "bufferView": view(image)} for image in images],
        "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(data)}]}
    while len(data) % 4:
        data.append(0)
    root["buffers"][0]["byteLength"] = len(data)
    text = json.dumps(root, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    with open(path, "wb") as file:
        file.write(struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(data)) + struct.pack("<II", len(text), 0x4E4F534A) + text +
                   struct.pack("<II", len(data), 0x004E4942) + bytes(data))
    return sum(len(m.triangles) for m in meshes) + len(corners)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", nargs="?", default="monster.glb")
    parser.add_argument("--triangles", type=int, default=6000)
    parser.add_argument("--texture", type=int, default=128)
    args = parser.parse_args()
    print(f"{args.out}: {write(args.out, args.triangles, args.texture)} triangles")


if __name__ == "__main__":
    main()
