"""Measure the back of every four-legged monster and write src/seats.inc.

    python tools/generate_seats.py --game <game folder>

Reads costumes and the quadruped skeleton from the user's own Data/MMORPG.zip. The output holds one
point per animal in the space of its torso bone, no game data. Needs numpy.
"""
import argparse
from pathlib import Path
import re
import struct
import zipfile

import numpy as np

SKELETON = 'quadruped'
# Lowest back that carries a rider without the feet dragging on the ground.
MIN_BACK = 0.85
# Animals that live in water.
SKIP = {'shark', 'narwhal', 'axolotl', 'octopus'}
# A rider in the "ride" pose has the lowest point of the torso this far below the origin.
RIDER_SINK = 0.05


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def unpack(self, form):
        value = struct.unpack_from(form, self.data, self.at)
        self.at += struct.calcsize(form)
        return value

    def text(self):
        size, = self.unpack('>H')
        value = self.data[self.at:self.at + size].decode()
        self.at += size
        return value


def matrix(q, t, s=(1, 1, 1)):
    x, y, z, w = q
    m = np.eye(4)
    m[:3, :3] = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                          [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                          [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) @ np.diag(s)
    m[:3, 3] = t
    return m


def expect(reader, word):
    found = reader.text()
    if found != word:
        raise ValueError(f'model block {found!r} at byte {reader.at}, expected {word!r}')


def read_node(r):
    expect(r, 'ModelV1')
    node = {'name': r.text(), 'matrix': None, 'triangles': []}
    t, q, s = r.unpack('<3f'), r.unpack('<4f'), r.unpack('<3f')
    node['matrix'] = matrix(q, t, s)
    for _ in range(r.unpack('>I')[0]):
        expect(r, 'Fragment')
        r.text()  # material
        width = sum({'P': 3, 'N': 3, 'T': 2, 'C': 4}[c] for c in r.text())
        count, = r.unpack('>I')
        vertices = np.array(r.unpack(f'<{count * width}f')).reshape(count, width)[:, :3]
        expect(r, 'IndexBuffer')
        count, = r.unpack('>I')
        node['triangles'].append(vertices[np.array(r.unpack(f'>{count}I'))[:count // 3 * 3]].reshape(-1, 3, 3))
    node['children'] = [read_node(r) for _ in range(r.unpack('>I')[0])]
    return node


def move(triangles, m):
    return triangles @ m[:3, :3].T + m[:3, 3]


def triangles_of(root):
    found = []

    def walk(node, m):
        found.extend(move(t, m) for t in node['triangles'] if len(t))
        for child in node['children']:
            walk(child, m @ child['matrix'])

    walk(root, np.eye(4))  # the game drops the transform of a part's root node
    return np.concatenate(found)


def numbers(name, text, default):
    match = re.search(name + r' ([-\d. ]+)', text)
    return [float(x) for x in match.group(1).split()] if match else default


def torso_bone(archive):
    """World matrix of the torso bone in the first key of the idle animation."""
    text = archive.read(f'skeletons/{SKELETON}.van').decode('utf-8', 'replace')
    idle = next(a for a in re.split(r'mmoAnimation \{', text)[1:] if re.search(r'name "idle"', a[:80]))
    pose = {}
    for line in re.split(r'mmoAnimationNodeTimeline \{', idle)[1:]:
        name = re.search(r'nodeName "([^"]+)"', line).group(1)
        pose[name] = numbers('translation', line, None), numbers('rotation', line, None)

    def walk(node, m):
        local = node['matrix'].copy()
        t, q = pose.get(node['name'], (None, None))
        if q:
            local[:3, :3] = matrix(q, (0, 0, 0))[:3, :3]
        if t:
            local[:3, 3] = t
        m = m @ local
        if node['name'] == 'torso':
            return m
        return next((hit for hit in (walk(c, m) for c in node['children']) if hit is not None), None)

    return walk(read_node(Reader(archive.read(f'skeletons/{SKELETON}.vmb'))), np.eye(4))


def top(triangles, x, z):
    """Highest y at which the vertical line through (x, z) meets a triangle, or None."""
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    d = (b[:, 2] - c[:, 2]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 2] - c[:, 2])
    flat = abs(d) < 1e-12
    d = np.where(flat, 1, d)
    u = ((b[:, 2] - c[:, 2]) * (x - c[:, 0]) + (c[:, 0] - b[:, 0]) * (z - c[:, 2])) / d
    v = ((c[:, 2] - a[:, 2]) * (x - c[:, 0]) + (a[:, 0] - c[:, 0]) * (z - c[:, 2])) / d
    hit = ~flat & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
    heights = (u * a[:, 1] + v * b[:, 1] + (1 - u - v) * c[:, 1])[hit]
    return heights.max() if len(heights) else None


def seat(archive, name, bone):
    """(seat in torso space, back height) or None without a torso model."""
    text = archive.read(f'costumes/{name}.costume').decode('utf-8', 'replace')
    for block in re.split(r'mmoCostumePartDescriptor \{', text)[1:]:
        if re.search(r'boneName "([^"]+)"', block).group(1) != 'torso':
            continue
        model = re.search(r'modelFilename "([^"]+)"', block)
        if not model:
            return None
        offset = block.split('attachment')[0]
        part = matrix(numbers('rotation', offset, [0, 0, 0, 1]), numbers('translation', offset, [0, 0, 0]))
        scale = numbers('modelScale', block, [1])[0]
        body = move(triangles_of(read_node(Reader(archive.read(model.group(1))))), bone @ part @ np.diag([scale] * 3 + [1]))
        low, high = body[:, :, 2].min(), body[:, :, 2].max()
        middle = (low + high) / 2
        # The highest point under the rider, so that a ridge does not cut through them.
        backs = [top(body, 0.01, middle + d * (high - low)) for d in (-0.08, -0.04, 0, 0.04, 0.08)]
        backs = [b for b in backs if b is not None]
        if not backs:
            return None
        world = np.array([0, max(backs) + RIDER_SINK, middle, 1])
        # The game moves the bone itself by the offset of the part and measures the saddle from there.
        return (np.linalg.inv(bone @ part) @ world)[:3], max(backs)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, default=Path(__file__).resolve().parents[1] / 'src/seats.inc')
    args = parser.parse_args()
    rows = []
    with zipfile.ZipFile(args.game / 'Data/MMORPG.zip') as archive:
        bone = torso_bone(archive)
        for path in sorted(p for p in archive.namelist() if p.startswith('costumes/') and p.endswith('.costume')):
            name = path[9:-8]
            if f'actorName "{SKELETON}"' not in archive.read(path).decode('utf-8', 'replace'):
                continue
            found = None if name in SKIP else seat(archive, name, bone)
            if not found or found[1] < MIN_BACK:
                print(f'info: {name} skipped, ' + ('no mount' if not found else f'back at {found[1]:.2f}'))
                continue
            rows.append(f'{{"{name}",{{{", ".join(f"{v:.3f}f" for v in found[0] + 0.0)}}}}},')
            print(f'info: {name} back at {found[1]:.2f}')
    args.output.write_text('// Written by tools/generate_seats.py. Seat points in the space of the torso bone.\n'
                           + '\n'.join(rows) + '\n', encoding='utf-8', newline='\n')
    print(f'info: {len(rows)} seats in {args.output}')


if __name__ == '__main__':
    main()
