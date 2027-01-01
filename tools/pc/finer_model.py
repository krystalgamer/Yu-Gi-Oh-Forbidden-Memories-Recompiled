#!/usr/bin/env python3
"""A disc monster with more polygons, for the tests of bigger battle models (notes/modding.md, "Bigger models"): the same shape,
its shaded triangles cut in two at their longest edge, the largest first, until its GPU packets are as many bytes as wanted.
Made from the player's own disc as a test runs; nothing of the disc is kept in the repository. The tests cut card 35's.
It is no tool for any monster: of the disc's 722 records the game's check (model_check.c) takes 591 so cut. 98 come out
broken (card 4's, 9's and 81's, for three), and 33 are not cut: no monster, or none with a plain shaded triangle.

    finer(record, packets) -> the file of a "models" entry: the model data, in whole sectors, and the record's other 180
"""
import heapq
import struct

SECTOR = 2048
DATA_SECTORS = 96
MOST = 520000   # MODEL_PACKETS_MOST, src/pc/models/model_check.h
OFFSET = 0x80000000
GT3 = 0x0D
# A polygon's bytes in a frame, by its type's low byte without the window's bit: flat and shaded, triangles and quads.
BYTES = {0x09: 32, 0x0D: 40, 0x11: 40, 0x15: 52}


def primitives(words):
    """(unit, the primitive's place, its header's place, type, how many polygons) of all that is drawn (without a texture: not)."""
    for unit in range(words[3]):
        block = words[4 + unit] & 0x7FFFFFFF
        while block and block != 0x7FFFFFFF:
            following, header, count = words[block], words[block + 1] & 0x7FFFFFFF, words[block + 2] & 0x7FFFFFFF
            at = block + 3
            for _ in range(count):
                kind, size = words[at], words[at + 1]
                if kind >> 24 in (0, 1) and kind & 0xFF & ~2 in BYTES and not kind & 0x00800000 or kind == 0x0080000D:
                    yield unit, at, header, kind, size >> 16 & 0x7FFF
                at += 1 + (size & 0xFFFF)
            block = 0x7FFFFFFF if following == 0xFFFFFFFF else following & 0x7FFFFFFF


def packets_of(words):
    return sum(count * (BYTES[kind & 0xFF & ~2] + (8 if kind & 0x200 else 0)) for _, _, _, kind, count in primitives(words))


def finer(record, packets):
    data = bytearray(record[:DATA_SECTORS * SECTOR])
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    drawn = list(primitives(words))
    plain = [one for one in drawn if one[3] >> 24 == 0 and not one[3] & 0x200]
    headers = {one[2] for one in plain}
    assert len(headers) == 1, "its plain polygons have more than one set of corners"
    header = headers.pop()
    records, corners, normals = (words[header + k] & 0x7FFFFFFF for k in (1, 2, 3))

    def vectors(start, most):
        return [struct.unpack_from("<4h", data, (start + 2 * i) * 4) for i in range(most + 1)]

    # Every polygon of that header, with its numbers.
    shapes = {}
    top_corner = top_normal = 0
    for unit, at, _, kind, count in plain:
        length = {0x09: 5, 0x0D: 6, 0x11: 6, 0x15: 7}[kind & 0xFF]
        rows = [list(struct.unpack_from(f"<{length * 2}H", data, (records + words[at + 2] + i * length) * 4)) for i in range(count)]
        shapes[at] = kind, rows
        for row in rows:
            smooth, quad = kind & 4, kind & 0xFF >= 0x11
            for k in range(4 if quad else 3):
                corner = row[7 + k * 2] if smooth else row[(8 if quad else 7) + k]
                normal = row[5 if quad and not k else 6 + k * 2] if smooth else row[7 if quad else 6]
                top_corner, top_normal = max(top_corner, corner), max(top_normal, normal)
    corner_list, normal_list = vectors(corners, top_corner), vectors(normals, top_normal)

    def length(row, a, b):
        p, q = corner_list[row[7 + a * 2]], corner_list[row[7 + b * 2]]
        return sum((p[i] - q[i]) ** 2 for i in range(3))

    middles = {}

    def middle(row, a, b):
        """The corner, the normal and the texel between two of a triangle's: one for all who share that edge."""
        key = tuple(sorted(((row[7 + a * 2], row[6 + a * 2]), (row[7 + b * 2], row[6 + b * 2]))))
        if key not in middles:
            p, q = corner_list[key[0][0]], corner_list[key[1][0]]
            m, n = normal_list[key[0][1]], normal_list[key[1][1]]
            corner_list.append(tuple((p[i] + q[i]) // 2 for i in range(3)) + (0,))
            total = [m[i] + n[i] for i in range(3)]
            size = max(1.0, sum(v * v for v in total) ** 0.5)
            normal_list.append(tuple(int(v * 4096 / size) for v in total) + (0,))
            middles[key] = len(corner_list) - 1, len(normal_list) - 1
        u = ((row[a * 2] & 255) + (row[b * 2] & 255)) // 2
        v = ((row[a * 2] >> 8) + (row[b * 2] >> 8)) // 2
        return middles[key] + (v << 8 | u,)

    heap = []
    order = 0
    for at, (kind, rows) in shapes.items():
        if kind & 0xFF != GT3:
            continue
        for i, row in enumerate(rows):
            sides = [(length(row, a, b), a, b) for a, b in ((0, 1), (1, 2), (2, 0))]
            heapq.heappush(heap, (-max(sides)[0], order, at, i))
            order += 1
    assert heap, "it has no plain shaded triangle to cut"
    now = packets_of(words)
    while now + BYTES[GT3] <= packets:
        _, _, at, i = heapq.heappop(heap)
        rows = shapes[at][1]
        row = rows[i]
        _, a, b = max((length(row, a, b), a, b) for a, b in ((0, 1), (1, 2), (2, 0)))
        corner, normal, texel = middle(row, a, b)
        first, second = list(row), list(row)
        for new, k in ((first, b), (second, a)):
            new[k * 2], new[6 + k * 2], new[7 + k * 2] = texel, normal, corner
        rows[i] = first
        rows.append(second)
        for which in (i, len(rows) - 1):
            heapq.heappush(heap, (-max(length(rows[which], a, b) for a, b in ((0, 1), (1, 2), (2, 0))), order, at, which))
            order += 1
        now += BYTES[GT3]
    assert len(corner_list) <= 0x10000 and len(normal_list) <= 0xFFFF

    # The new sections go after all there is; what they stand for is left where it was.
    end = (words[0] + 3) // 4
    out = bytearray(data[:end * 4])
    header_words = {}

    def section(k, content):
        header_words[header + k] = OFFSET | len(out) // 4
        out.extend(content)
        out.extend(bytes(-len(out) % 4))

    rows_out, places = bytearray(), {}
    for at, (_, rows) in shapes.items():
        places[at] = len(rows_out) // 4, len(rows)
        for row in rows:
            rows_out += struct.pack(f"<{len(row)}H", *row)
    section(1, rows_out)
    section(2, b"".join(struct.pack("<4h", *one) for one in corner_list))
    section(3, b"".join(struct.pack("<4h", *one) for one in normal_list))
    header_words[0] = len(out)
    for at, (offset, count) in places.items():
        header_words[at + 1] = words[at + 1] & 0x8000FFFF | count << 16
        header_words[at + 2] = offset
    for place, value in header_words.items():
        struct.pack_into("<I", out, place * 4, value)
    out.extend(bytes(-len(out) % SECTOR))
    out.extend(bytes(max(0, (DATA_SECTORS + 1) * SECTOR - len(out))))   # more than a record has: a bigger model
    made = struct.unpack(f"<{len(out) // 4}I", out)
    assert packets_of(made) == now and packets - now < BYTES[GT3]
    return bytes(out) + record[DATA_SECTORS * SECTOR:]
