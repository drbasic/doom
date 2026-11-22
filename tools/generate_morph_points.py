"""Generate launcher morphs. Pass the Natural Earth GeoJSON path documented in earth_coast.py."""

import subprocess
import sys
from dataclasses import dataclass
from itertools import combinations, pairwise, product
from math import ceil, cos, cosh, dist, exp, hypot, pi, sin, sqrt, tau
from pathlib import Path
from tempfile import TemporaryDirectory

from earth_coast import coast_points


@dataclass
class Geometry:
    points: list
    vertices: tuple = ()
    faces: tuple = ()


def quantize(x, y, z):
    return round(x), round(y), round(z)


def grid_mesh(points, rows, cols, row_step, col_step, wrap_rows=False, wrap_cols=False):
    def samples(size, step, wrap):
        values = list(range(0, size, step))
        if not wrap and values[-1] != size - 1:
            values.append(size - 1)
        return values

    source_rows, source_cols = samples(rows, row_step, wrap_rows), samples(cols, col_step, wrap_cols)
    vertices = [points[y * cols + x] for y in source_rows for x in source_cols]
    height, width = len(source_rows), len(source_cols)
    faces = []
    for y in range(height - (not wrap_rows)):
        for x in range(width - (not wrap_cols)):
            right, bottom = (x + 1) % width, (y + 1) % height
            faces.append((y * width + x, y * width + right, bottom * width + right, bottom * width + x))
    return vertices, faces


def distance_squared(a, b):
    x, y, z = a
    u, v, w = b
    return (x - u) ** 2 + (y - v) ** 2 + (z - w) ** 2


def mesh_edges(faces):
    return {tuple(sorted(edge)) for face in faces for edge in pairwise((*face, face[0]))}


def add_edge_midpoints(points, vertices, edges, divisions):
    result = dict.fromkeys(points)
    for start, end in sorted(edges):
        a, b = vertices[start], vertices[end]
        for i in range(divisions):
            t = (i + 0.5) / divisions
            result[quantize(*(x + (y - x) * t for x, y in zip(a, b)))] = None
    return list(result)


def triangle_mesh(vertices, faces, divisions, internal_edges=()):
    points = {}

    def add(face, u, v, w):
        a, b, c = (vertices[index] for index in face)
        point = quantize(*(u * x + v * y + w * z for x, y, z in zip(a, b, c)))
        points[point] = None

    for face in faces:
        for u in range(divisions + 1):
            for v in range(divisions - u + 1):
                add(face, u / divisions, v / divisions, (divisions - u - v) / divisions)

    edges = mesh_edges(faces).difference(internal_edges)
    return Geometry(add_edge_midpoints(points, vertices, edges, divisions), vertices, faces)


def polygon_mesh(vertices, faces, count):
    edges = mesh_edges(faces)
    outline = {}
    for start, end in sorted(edges):
        a, b = vertices[start], vertices[end]
        sections = ceil(dist(a, b) / 4)
        for i in range(sections + 1):
            outline[quantize(*(x + (y - x) * i / sections for x, y in zip(a, b)))] = None

    candidates = set()
    for face in faces:
        a = vertices[face[0]]
        for left, right in pairwise(face[1:]):
            b, c = vertices[left], vertices[right]
            sections = ceil(max(dist(a, b), dist(b, c), dist(c, a)) / 3)
            for i in range(sections + 1):
                for j in range(sections + 1 - i):
                    candidates.add(quantize(*(
                        (i * x + j * y + (sections - i - j) * z) / sections
                        for x, y, z in zip(a, b, c)
                    )))

    # Keep the edge points and fill the faces from the largest gaps in the mesh.
    points = list(outline)
    clearance = {
        point: min(distance_squared(point, edge) for edge in points)
        for point in sorted(candidates - outline.keys())
    }
    while len(points) < count:
        point = max(clearance, key=clearance.__getitem__)
        points.append(point)
        del clearance[point]
        for other, current in clearance.items():
            clearance[other] = min(current, distance_squared(point, other))
    assert len(points) == count
    return Geometry(points, vertices, faces)


def platonic_solids(count):
    tetra_vertices = ((32, 32, 32), (32, -32, -32), (-32, 32, -32), (-32, -32, 32))
    tetrahedron = polygon_mesh(tetra_vertices, tuple(combinations(range(4), 3)), count)

    phi = (1 + sqrt(5)) / 2
    ico_vertices = [
        point
        for sign_a, sign_b in product((-1, 1), repeat=2)
        for point in ((0, sign_a, sign_b * phi), (sign_b * phi, 0, sign_a), (sign_a, sign_b * phi, 0))
    ]
    ico_faces = [
        face for face in combinations(range(12), 3)
        if all(abs(distance_squared(ico_vertices[i], ico_vertices[j]) - 4) < 1e-6
               for i, j in combinations(face, 2))
    ]
    ico_scale = 53 / sqrt(1 + phi * phi)
    icosahedron = polygon_mesh(
        [tuple(ico_scale * axis for axis in v) for v in ico_vertices], ico_faces, count,
    )

    # The face centres of the icosahedron are the vertices of its dual, the dodecahedron.
    centres = [tuple(sum(ico_vertices[i][axis] for i in face) / 3 for axis in range(3))
               for face in ico_faces]
    dod_scale = 55 / hypot(*centres[0])
    dod_faces = []
    for vertex in range(12):
        neighbours = [i for i, face in enumerate(ico_faces) if vertex in face]
        pentagon = [neighbours.pop(0)]
        while neighbours:
            last = ico_faces[pentagon[-1]]
            adjacent = next(i for i in neighbours if len(set(last).intersection(ico_faces[i])) == 2)
            pentagon.append(adjacent)
            neighbours.remove(adjacent)
        dod_faces.append(pentagon)
    dodecahedron = polygon_mesh(
        [tuple(dod_scale * axis for axis in centre) for centre in centres], dod_faces, count,
    )
    return tetrahedron, dodecahedron, icosahedron


def mobius_strip():
    points = []
    for i in range(86):
        angle = i * tau / 86
        for j in range(-3, 4):
            offset = 6 * j
            radius = 36 + offset * cos(angle / 2)
            points.append(quantize(radius * cos(angle), offset * sin(angle / 2), radius * sin(angle)))
    return Geometry(points, *grid_mesh(points + points[:7][::-1], 87, 7, 3, 2))


def trefoil_knot():
    points = []
    for i in range(86):
        angle = i * tau / 86
        radius = 29 + 11 * cos(3 * angle)
        dr = -33 * sin(3 * angle)
        cos_angle, sin_angle = cos(2 * angle), sin(2 * angle)
        x, y, z = radius * cos_angle, 14 * sin(3 * angle), radius * sin_angle
        dx = dr * cos_angle - 2 * radius * sin_angle
        dy = 42 * cos(3 * angle)
        dz = dr * sin_angle + 2 * radius * cos_angle
        horizontal_speed, speed = hypot(dx, dz), hypot(dx, dy, dz)
        # Two unit vectors perpendicular to the tangent form the circular tube.
        nx, nz = dz / horizontal_speed, -dx / horizontal_speed
        bx, by, bz = dy * nz / speed, horizontal_speed / speed, -dy * nx / speed
        for j in range(7):
            tube_angle = (j + 0.5 * (i % 2)) * tau / 7
            u, v = 6.5 * cos(tube_angle), 6.5 * sin(tube_angle)
            points.append(quantize(x + u * nx + v * bx, y + v * by, z + u * nz + v * bz))
    return Geometry(points, *grid_mesh(points, 86, 7, 2, 1, wrap_rows=True, wrap_cols=True))


def star(count):
    rim = []
    for i in range(10):
        angle = i * tau / 10
        radius = 55 if i % 2 == 0 else 24
        rim.append((radius * sin(angle), radius * cos(angle), 0))
    faces = [(i, (i + 1) % 10, tip) for tip in (10, 11) for i in range(10)]
    return polygon_mesh([*rim, (0, 0, 23), (0, 0, -23)], faces, count)


def double_helix():
    points = []
    for side in (-1, 1):
        for i in range(47):
            t = i / 46
            angle = 1.75 * tau * (t - 0.5)
            y = 88 * (t - 0.5)
            sin_angle, cos_angle = side * sin(angle), side * cos(angle)
            for j in range(5):
                section = tau * (j + 0.5 * (i % 2)) / 5
                radial = 25 + 4 * cos(section)
                cross = 4 * sin(section)
                points.append(quantize(radial * cos_angle + 0.30 * cross * sin_angle,
                                       y + 0.95 * cross,
                                       radial * sin_angle - 0.30 * cross * cos_angle))
    for i in range(12):
        t = (i + 0.5) / 12
        angle = 1.75 * tau * (t - 0.5)
        for j in range(-5, 6):
            radial = j * 4
            points.append(quantize(radial * cos(angle), 88 * (t - 0.5), radial * sin(angle)))
    parts = [grid_mesh(points[i:i + 235], 47, 5, 2, 1, wrap_cols=True) for i in (0, 235)]
    for i in range(470, len(points), 11):
        parts.append(crossbar(points[i], points[i + 10]))
    return Geometry(points, *combine_mesh(parts))


def catenoid():
    points = []
    for ring in range(14):
        t = (ring - 6.5) / 6.5
        radius = 13 * cosh(1.64 * t)
        for i in range(49):
            angle = tau * (i + 0.5 * (ring % 2)) / 49
            points.append(quantize(radius * cos(angle), 40 * t, radius * sin(angle)))
    return Geometry(points, *grid_mesh(points, 14, 49, 1, 3, wrap_cols=True))


def spiral_shell():
    points = []
    for i in range(78):
        t = i / 77
        angle = 1.6 * tau * t
        radius = 11 * exp(1.15 * t)
        width = 2.6 + 10 * t
        for j in range(7):
            section = tau * j / 7
            radial = radius + width * cos(section)
            points.append(quantize(radial * cos(angle), radial * sin(angle),
                                   22 - 36 * t + width * sin(section)))
    return Geometry(points, *grid_mesh(points, 78, 7, 2, 1, wrap_cols=True))


def ring_hull(center, sections, sides=6):
    vertices = [
        (center + width * cos(angle * tau / sides), height * sin(angle * tau / sides), z)
        for z, width, height in sections
        for angle in range(sides)
    ]
    faces = [tuple(range(sides)), tuple(range(len(vertices) - sides, len(vertices)))]
    for start in range(0, len(vertices) - sides, sides):
        for i in range(sides):
            a, b = start + i, start + (i + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    return vertices, faces


def crossbar(start, end):
    length = dist(start, end)
    ux, uz = (end[0] - start[0]) / length, (end[2] - start[2]) / length
    vertices, faces = ring_hull(0, ((0, 1, 1), (length, 1, 1)))
    return ([(start[0] + ux * z - uz * x, start[1] + y, start[2] + uz * z + ux * x)
             for x, y, z in vertices], faces)


def combine_mesh(parts):
    vertices, faces = [], []
    for part_vertices, part_faces in parts:
        first = len(vertices)
        faces.extend(tuple(first + index for index in face) for face in part_faces)
        vertices.extend(part_vertices)
    return vertices, faces


def joined_mesh(parts, count):
    return polygon_mesh(*combine_mesh(parts), count)


def crystal_cluster():
    parts = []
    for x, lean, sections in (
        (0, -0.19, ((-29, 14, 13), (25, 14, 13), (52, 1.5, 1.5))),
        (-23, -0.38, ((-29, 11, 11), (5, 11, 11), (24, 1.5, 1.5))),
        (20, 0.41, ((-30, 11, 10), (10, 11, 10), (33, 1.5, 1.5))),
    ):
        vertices, faces = ring_hull(x, sections)
        parts.append(([(a + c * lean, c, b) for a, b, c in vertices], faces))
    return joined_mesh(parts, 640)


MULTICOLOR = {
    "Double helix": (((80, 216, 255), (255, 79, 183), (153, 245, 126)),
                     lambda i, x, y, z: i // 235),
    "Crystal cluster": (((125, 75, 255), (58, 235, 223), (255, 110, 197)),
                        lambda i, x, y, z: 1 if x > 12 else 2 if y > 12 else 0),
}


def shapes(earth_path):
    grid = range(-5, 6)
    directions = [
        (x / 5, y / 5, z / 5)
        for x in grid
        for y in grid
        for z in grid
        if max(abs(x), abs(y), abs(z)) == 5
    ]
    count = len(directions)
    sphere = []
    golden_angle = pi * (3 - sqrt(5))
    for i in range(count):
        y = 1 - (2 * i + 1) / count
        radius = sqrt(1 - y * y)
        angle = i * golden_angle
        sphere.append(quantize(48 * radius * cos(angle), 48 * y, 48 * radius * sin(angle)))

    torus = []
    major_radius, minor_radius = 37, 15
    for ring in range(14):
        fraction = (ring + 0.5) * tau / 14
        # Invert the area swept along the tube so the inner rim has fewer points.
        tube = fraction
        for _ in range(6):
            tube -= (tube + minor_radius / major_radius * sin(tube) - fraction) / (
                1 + minor_radius / major_radius * cos(tube)
            )
        radius = major_radius + minor_radius * cos(tube)
        for i in range(43):
            angle = tau * (i + 0.5 * (ring % 2)) / 43
            torus.append(quantize(radius * cos(angle), minor_radius * sin(tube), radius * sin(angle)))

    cube = Geometry([quantize(34 * x, 34 * y, 34 * z) for x, y, z in directions],
                    tuple(product((-34, 34), repeat=3)),
                    ((0, 1, 3, 2), (4, 5, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5), (0, 1, 5, 4), (2, 3, 7, 6)))
    cube.points = add_edge_midpoints(cube.points, cube.vertices, mesh_edges(cube.faces), len(grid) - 1)
    pyramid = triangle_mesh(
        ((-38, -23, -38), (38, -23, -38), (38, -23, 38), (-38, -23, 38), (0, 52, 0)),
        ((0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4), (0, 1, 2), (0, 2, 3)),
        divisions=14, internal_edges=((0, 2),),
    )
    octahedron = triangle_mesh(
        ((-56, 0, 0), (0, 0, -56), (56, 0, 0), (0, 0, 56), (0, 56, 0), (0, -56, 0)),
        tuple((i, (i + 1) % 4, tip) for tip in (4, 5) for i in range(4)),
        divisions=12,
    )

    tetrahedron, dodecahedron, icosahedron = platonic_solids(count)
    return (
        ("Sphere", Geometry(sphere), (73, 196, 255)),
        ("Earth", Geometry(coast_points(earth_path, count, 48)), (81, 240, 189)),
        ("Torus", Geometry(torus, *grid_mesh(torus, 14, 43, 1, 2, wrap_rows=True, wrap_cols=True)), (255, 140, 49)),
        ("Mobius strip", mobius_strip(), (255, 75, 203)),
        ("Trefoil knot", trefoil_knot(), (57, 238, 175)),
        ("Cube", cube, (132, 146, 255)),
        ("Pyramid", pyramid, (255, 197, 75)),
        ("Tetrahedron", tetrahedron, (255, 83, 66)),
        ("Octahedron", octahedron, (186, 101, 255)),
        ("Dodecahedron", dodecahedron, (145, 235, 65)),
        ("Icosahedron", icosahedron, (57, 130, 255)),
        ("Five-point star", star(500), (255, 26, 18)),
        ("Double helix", double_helix(), (98, 209, 255)),
        ("Catenoid", catenoid(), (255, 104, 158)),
        ("Spiral shell", spiral_shell(), (255, 158, 89)),
        ("Crystal cluster", crystal_cluster(), (125, 75, 255)),
    )


def all_assignments(figures):
    coords = [str(len(figures))]
    for _, geometry, _ in figures:
        coords.append(str(len(geometry.points)))
        coords.extend(f"{x} {y} {z}" for x, y, z in geometry.points)
    with TemporaryDirectory() as directory:
        solver = Path(directory) / "morph_assignment"
        source = Path(__file__).with_name("morph_assignment.cpp")
        subprocess.run(["c++", "-std=c++17", "-O3", str(source), "-o", str(solver)], check=True)
        output = subprocess.run([str(solver)], input="\n".join(coords), text=True,
                                stdout=subprocess.PIPE, check=True).stdout.splitlines()
    assert len(output) == len(figures) * (len(figures) - 1) // 2
    return output


def rows(values, width):
    for i in range(0, len(values), width):
        yield "        " + ", ".join(values[i:i + width]) + ","


def main(earth_path):
    figures = shapes(earth_path)
    counts = [len(geometry.points) for _, geometry, _ in figures]
    tint_counts = [len(MULTICOLOR[name][0]) if name in MULTICOLOR else 1 for name, _, _ in figures]
    header = [
        "// Generated by tools/generate_morph_points.py.",
        "// Earth's coastline data comes from Natural Earth (public domain).",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace MorphGeometry {",
        "",
        "struct Point { int8_t x, y, z; };",
        f"constexpr int MaxPointCount = {max(counts)};",
        f"constexpr int ShapeCount = {len(figures)};",
        "constexpr int SphereShape = 0;",
        f"constexpr int EarthShape = {next(i for i, (name, _, _) in enumerate(figures) if name == 'Earth')};",
        f"constexpr int StarShape = {next(i for i, (name, _, _) in enumerate(figures) if name == 'Five-point star')};",
        f"constexpr int HelixShape = {next(i for i, (name, _, _) in enumerate(figures) if name == 'Double helix')};",
        "",
        "constexpr int PointCounts[ShapeCount] = {" + ", ".join(map(str, counts)) + "};",
        "",
        "constexpr Point Shapes[ShapeCount][MaxPointCount] = {",
    ]
    for name, geometry, _ in figures:
        points = geometry.points
        assert len(set(points)) == len(points), name
        header.append(f"    {{ // {name}")
        header.extend(rows([f"{{{x}, {y}, {z}}}" for x, y, z in points], 8))
        header.append("    },")
    header.extend(["};", "", "// Each row maps the larger shape to the smaller (ties use the lower shape index).",
                   "constexpr uint16_t PointMatches[ShapeCount * (ShapeCount - 1) / 2][MaxPointCount] = {"])
    assignments = all_assignments(figures)
    for high in range(1, len(figures)):
        for low in range(high):
            indices = assignments[high * (high - 1) // 2 + low].split()
            assert len(indices) == max(counts[low], counts[high])
            assert set(map(int, indices)) == set(range(min(counts[low], counts[high])))
            header.append(f"    {{ // {figures[low][0]} and {figures[high][0]}")
            header.extend(rows(indices, 16))
            header.append("    },")
    header.extend(["};", "", "constexpr float Radii[ShapeCount] = {"])
    for name, geometry, _ in figures:
        radius = ceil(max(hypot(*point) for point in geometry.points))
        header.append(f"    {radius}.0f, // {name}")
    header.extend(["};", "", f"constexpr int MaxTints = {max(tint_counts)};",
                   "constexpr uint8_t TintCounts[ShapeCount] = {" + ", ".join(map(str, tint_counts)) + "};",
                   "constexpr uint8_t Tints[ShapeCount][MaxTints][3] = {"])
    for name, _, tint in figures:
        tints = MULTICOLOR[name][0] if name in MULTICOLOR else (tint,)
        colors = ", ".join(f"{{{r}, {g}, {b}}}" for r, g, b in tints)
        header.append(f"    {{{colors}}}, // {name}")
    header.extend(["};", "", "constexpr uint8_t PointTints[ShapeCount][MaxPointCount] = {"])
    for name, geometry, _ in figures:
        if name not in MULTICOLOR:
            header.append(f"    {{}}, // {name}")
            continue
        tints, role = MULTICOLOR[name]
        channels = [role(i, *point) for i, point in enumerate(geometry.points)]
        assert set(channels) == set(range(len(tints))), name
        header.append(f"    {{ // {name}")
        header.extend(rows(list(map(str, channels)), 32))
        header.append("    },")
    header.extend(["};", "", "struct Triangle { uint16_t a, b, c; };",
                   "struct Surface { uint16_t vertex, vertices, triangle, triangles; };",
                   f"constexpr int MaxSurfaceVertices = {max(len(g.vertices) for _, g, _ in figures)};",
                   "constexpr Surface Surfaces[ShapeCount] = {"])
    vertices, triangles = [], []
    for name, geometry, _ in figures:
        faces = [(face[0], face[i], face[i + 1]) for face in geometry.faces for i in range(1, len(face) - 1)]
        header.append(f"    {{{len(vertices)}, {len(geometry.vertices)}, {len(triangles)}, {len(faces)}}}, // {name}")
        vertices.extend(quantize(*vertex) for vertex in geometry.vertices)
        triangles.extend(faces)
    header.extend(["};", "", "constexpr Point SurfaceVertices[] = {"])
    header.extend(rows([f"{{{x}, {y}, {z}}}" for x, y, z in vertices], 8))
    header.extend(["};", "", "constexpr Triangle SurfaceTriangles[] = {"])
    header.extend(rows([f"{{{a}, {b}, {c}}}" for a, b, c in triangles], 8))
    header.extend(["};", "", "} // namespace MorphGeometry", ""])
    root = Path(__file__).resolve().parents[1]
    (root / "firmware/launcher/main/morph_points.h").write_text("\n".join(header), encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1])
