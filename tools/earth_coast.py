"""Sample coastlines on a sphere from Natural Earth 1:110m (public domain).

Input: https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/ne_110m_admin_0_countries.geojson
"""

import json
from math import ceil, cos, radians, sin


MAP_WIDTH, MAP_HEIGHT = 360, 180


def polygons(features):
    for feature in features:
        geometry = feature["geometry"]
        if geometry["type"] == "Polygon":
            yield geometry["coordinates"]
        elif geometry["type"] == "MultiPolygon":
            yield from geometry["coordinates"]


def land_mask(features):
    mask = [bytearray(MAP_WIDTH) for _ in range(MAP_HEIGHT)]
    for rings in polygons(features):
        edges = [(a, b) for ring in rings for a, b in zip(ring, ring[1:])]
        latitudes = [point[1] for ring in rings for point in ring]
        for row in range(max(0, ceil(89.5 - max(latitudes))), min(MAP_HEIGHT, ceil(89.5 - min(latitudes)))):
            lat = 89.5 - row
            crossings = []
            for (lon_a, lat_a), (lon_b, lat_b) in edges:
                if (lat_a <= lat < lat_b) or (lat_b <= lat < lat_a):
                    crossings.append(lon_a + (lon_b - lon_a) * (lat - lat_a) / (lat_b - lat_a))
            crossings.sort()
            for left, right in zip(crossings[::2], crossings[1::2]):
                start, stop = max(0, ceil(left + 179.5)), min(MAP_WIDTH, ceil(right + 179.5))
                mask[row][start:stop] = b"\1" * (stop - start)
    return mask


def coast_points(path, count, radius):
    with open(path, encoding="utf-8") as source:
        land = land_mask(json.load(source)["features"])

    def point(lat, lon):
        # Face Africa towards the camera near the beginning of the Earth's turn.
        latitude, longitude = radians(lat), radians(lon + 180)
        ring = radius * cos(latitude)
        return round(ring * sin(longitude)), round(radius * sin(latitude)), round(ring * cos(longitude))

    # Sample only the boundaries between land and water, including across the map seam.
    candidates = set()
    for y, row in enumerate(land):
        for x, cell in enumerate(row):
            if cell != row[(x + 1) % MAP_WIDTH]:
                candidates.add(point(89.5 - y, x - 179))
            if y + 1 < MAP_HEIGHT and cell != land[y + 1][x]:
                candidates.add(point(89 - y, x - 179.5))

    # Pick the farthest unused point from the current set at each step.
    # Distance in 3D avoids over-sampling the high latitudes of the input map.
    clearance = dict.fromkeys(sorted(candidates), float("inf"))
    points = []
    while len(points) < count:
        point_xyz = max(clearance, key=clearance.__getitem__)
        points.append(point_xyz)
        del clearance[point_xyz]
        for other, current in clearance.items():
            distance = sum((a - b) ** 2 for a, b in zip(point_xyz, other))
            clearance[other] = min(current, distance)
    return points
