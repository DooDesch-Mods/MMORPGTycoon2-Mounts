"""Measure the back of every four-legged monster and write src/seats.inc.

    python tools/generate_seats.py --game <game folder>

Reads costumes, the quadruped skeleton and its run from the user's own Data/MMORPG.zip. The output holds
measurements of each animal in the space of its torso bone, no game data. Needs numpy.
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
# The rider, as src/pose.h poses them: hip joints above the seat, their distance from the middle, the part
# of the leg that touches the animal and its thickness.
HIP_HEIGHT, HIP_SIDE, LEG, LEG_RADIUS = 0.07, 0.13, (0.2, 0.4), 0.03
MIN_LEGS = 40  # degrees; with less, the rider looks like standing
SINK = 0.10  # how deep the seat lies in the back
HEAD_ROOM = 0.42  # distance from the rider's chest to the head and horns of the animal
CELL = 0.05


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


def turn_x(a):
    return np.array([[1, 0, 0], [0, np.cos(a), -np.sin(a)], [0, np.sin(a), np.cos(a)]])


def turn_z(a):
    return np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])


def sample(keys, t):
    """Value of a list of (time, vector) at time t, or None without keys."""
    if not keys:
        return None
    for (a, x), (b, y) in zip(keys, keys[1:]):
        if a <= t <= b and b > a:
            if len(x) == 4 and x @ y < 0:
                y = -y
            value = x + (y - x) * (t - a) / (b - a)
            return value / np.linalg.norm(value) if len(value) == 4 else value
    return keys[-1][1] if t > keys[-1][0] else keys[0][1]


class Run:
    """The skeleton in its run."""

    def __init__(self, archive):
        self.root = read_node(Reader(archive.read(f'skeletons/{SKELETON}.vmb')))
        text = archive.read(f'skeletons/{SKELETON}.van').decode('utf-8', 'replace')
        run = next(a for a in re.split(r'mmoAnimation \{', text)[1:] if re.search(r'name "run"', a[:80]))
        self.keys, self.length = {}, 0
        for line in re.split(r'mmoAnimationNodeTimeline \{', run)[1:]:
            tracks = {}
            for kind in ('translation', 'rotation'):
                tracks[kind] = [(float(t), np.array([float(x) for x in v.split()]))
                                for t, v in re.findall(rf'time ([\d.]+)\s+{kind} ([-\d. ]+)', line)]
                self.length = max([self.length] + [t for t, _ in tracks[kind]])
            self.keys[re.search(r'nodeName "([^"]+)"', line).group(1)] = tracks

    def bones(self, parts, t):
        found = {}

        def walk(node, m):
            local = node['matrix'].copy()
            tracks = self.keys.get(node['name'], {})
            q, p = sample(tracks.get('rotation'), t), sample(tracks.get('translation'), t)
            if q is not None:
                local[:3, :3] = matrix(q, (0, 0, 0))[:3, :3]
            if p is not None:
                local[:3, 3] = p
            # The game puts the offset of a part between a bone and its parent.
            m = m @ (parts[node['name']]['offset'] if node['name'] in parts else np.eye(4)) @ local
            found[node['name']] = m
            for child in node['children']:
                walk(child, m)

        walk(self.root, np.eye(4))
        return found


def costume(text, archive):
    parts = {}
    for block in re.split(r'mmoCostumePartDescriptor \{', text)[1:]:
        offset = block.split('attachment')[0]
        model = re.search(r'modelFilename "([^"]+)"', block)
        scale = numbers('modelScale', block, [1])[0]
        parts[re.search(r'boneName "([^"]+)"', block).group(1)] = {
            'offset': matrix(numbers('rotation', offset, [0, 0, 0, 1]), numbers('translation', offset, [0, 0, 0])),
            'triangles': triangles_of(read_node(Reader(archive.read(model.group(1))))) * scale if model else None}
    return parts


def surface(triangles, step):
    """Points on the triangles, at most `step` apart for all but very large ones."""
    points = [triangles.reshape(-1, 3)]
    for a, b, c in triangles:
        longest = max(np.linalg.norm(b - a), np.linalg.norm(c - a), np.linalg.norm(c - b))
        n = min(int(np.ceil(longest / step)), 40)
        i, j = np.meshgrid(np.arange(n + 1), np.arange(n + 1))
        inside = i + j <= n
        points.append(a + (i[inside] / max(n, 1))[:, None] * (b - a) + (j[inside] / max(n, 1))[:, None] * (c - a))
    return np.concatenate(points)


def distance(points, a, b):
    """Smallest distance from the points to the line from a to b."""
    d = b - a
    t = np.clip((points - a) @ d / (d @ d), 0, 1)
    return np.linalg.norm(points - a - t[:, None] * d, axis=1).min()


def leg_turn(side, angle):
    return turn_z(side * angle) @ turn_x(-(0.35 + 0.22 * angle))


def seat(parts, run):
    """The best seat on an animal, or None without a torso model."""
    if parts.get('torso', {}).get('triangles') is None:
        return None
    drawn = {name: part['triangles'] for name, part in parts.items() if part['triangles'] is not None}
    steps = [run.bones(parts, t) for t in np.linspace(0, run.length, 6)[:-1]]
    torso = steps[0]['torso']
    back = surface(move(drawn['torso'], torso), 0.05)
    low, high = back[:, 2].min(), back[:, 2].max()
    # The run as seen from the torso: everything that the legs of the rider can hit.
    around = np.concatenate([surface(move(move(t, bones[name]), torso @ np.linalg.inv(bones['torso'])), 0.07)
                             for bones in steps for name, t in drawn.items()])
    heads = [surface(move(drawn[name], steps[0][name]), 0.06) for name in ('head', 'hat') if name in drawn]
    cells = {}
    for x, y, z in back:
        cell = int(np.floor(x / CELL)), int(np.floor(z / CELL))
        cells[cell] = max(cells.get(cell, -9), y)

    def height(z):
        # A high percentile instead of the maximum: spikes give way under the rider.
        under = [y for (i, j), y in cells.items() if -2 <= i < 2 and abs((j + 0.5) * CELL - z) < 0.12]
        return np.percentile(under, 62) if under else -9

    best = None
    for z in np.linspace(low + 0.22 * (high - low), low + 0.78 * (high - low), 25):
        y = height(z)
        slope = np.arctan2(height(z + 0.15) - height(z - 0.15), 0.3)
        room = min([distance(h, np.array([0, y + 0.3, z]), np.array([0, y + 1.1, z + 0.1])) for h in heads] or [9])
        near = back[(abs(back[:, 2] - z) < 0.15) & (back[:, 1] > y - 0.25)]
        width = np.ptp(near[:, 0]) if len(near) else 9
        cost = (1.2 * abs(slope) + 0.4 * width + 2.2 * abs((z - low) / (high - low) - 0.54) + 3 * max(0, HEAD_ROOM - room))
        if best is None or cost < best[0]:
            best = cost, z, y, slope
    _, z, y, slope = best
    at = np.array([0, y - SINK, z])

    def gait(bones):
        turn = bones['torso'][:3, :3] @ np.linalg.inv(torso[:3, :3])
        return np.arctan2(turn[2, 1], turn[2, 2])

    middle = np.mean([gait(bones) for bones in steps])
    pitch = 0.6 * np.clip(middle - slope, -0.35, 0.35)
    legs = 84
    while legs > MIN_LEGS:  # lower the legs until they touch
        lower = np.radians(legs - 2)
        touches = False
        for side in (-1, 1):
            hip = at + turn_x(pitch) @ [side * HIP_SIDE, HIP_HEIGHT, 0]
            leg = turn_x(pitch) @ leg_turn(side, lower) @ [0, -1, 0]
            touches |= distance(around, hip + leg * LEG[0], hip + leg * LEG[1]) < LEG_RADIUS
        if touches:
            break
        legs -= 2
    return {'at': (np.linalg.inv(torso) @ np.append(at, 1))[:3], 'pitch': pitch, 'legs': np.radians(legs), 'back': y}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, default=Path(__file__).resolve().parents[1] / 'src/seats.inc')
    args = parser.parse_args()
    rows = []
    with zipfile.ZipFile(args.game / 'Data/MMORPG.zip') as archive:
        run = Run(archive)
        for path in sorted(p for p in archive.namelist() if p.startswith('costumes/') and p.endswith('.costume')):
            name = path[9:-8]
            text = archive.read(path).decode('utf-8', 'replace')
            if f'actorName "{SKELETON}"' not in text:
                continue
            found = None if name in SKIP else seat(costume(text, archive), run)
            if not found or found['back'] < MIN_BACK:
                print(f'info: {name} skipped, ' + ('no mount' if not found else f'back at {found["back"]:.2f}'))
                continue
            point = ', '.join(f'{v:.3f}f' for v in found['at'] + 0.0)
            rows.append(f'{{"{name}", {{{point}}}, {found["pitch"]:.3f}f, {found["legs"]:.3f}f}},')
            print(f'info: {name} back at {found["back"]:.2f}, legs at {np.degrees(found["legs"]):.0f} degrees')
    args.output.write_text('// Written by tools/generate_seats.py. Columns: see Seat in ride.h.\n' + '\n'.join(rows) + '\n',
                           encoding='utf-8', newline='\n')
    print(f'info: {len(rows)} seats in {args.output}')


if __name__ == '__main__':
    main()
