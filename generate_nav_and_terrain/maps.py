#!/usr/bin/env python3
"""
maps.py - 1-bit map tile generator for E-Paper displays (ESP32 / SD card).

Builds two layers, each stored in ONE file (fast reads from the SD card, no space
wasted on FAT32 clusters):
  terrain_z14.bin - contour lines (and/or hillshading) from the Copernicus GLO-30 elevation model
  roads_z14.bin   - roads, paths, railways and rivers from OpenStreetMap

On the device, just draw both layers on top of each other (bitwise OR).

Examples:
  # Map of the whole area of a downloaded file (e.g. a voivodeship from download.geofabrik.de)
  python maps.py generate --pbf mazowieckie-latest.osm.pbf

  # Warsaw (roads downloaded automatically from the Overpass API)
  python maps.py generate --area warsaw --out sdcard

  # All of Poland (roads from a PBF file: https://download.geofabrik.de/europe/poland.html)
  python maps.py generate --area poland --pbf poland-latest.osm.pbf --out sdcard

  # Custom rectangle: west south east north
  python maps.py generate --bbox 20.95 52.15 21.10 52.27 --out sdcard

  # Preview a 296x128 screen around a point (check without the device)
  python maps.py preview --dir sdcard --lat 52.2297 --lon 21.0122

Requirements: pip install numpy pillow scipy rasterio
              pip install osmium        (only for --pbf)

Data: Copernicus DEM GLO-30 (c) DLR/Airbus, ESA; roads (c) OpenStreetMap contributors (ODbL).
"""

import argparse
import hashlib
import json
import math
import os
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib
from array import array
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

try:
    from scipy.ndimage import gaussian_filter, label
except ImportError:  # smoothing and cleanup are optional
    gaussian_filter = label = None

TILE = 256                 # 256x256 px tiles
CHUNK = 8                  # render 8x8 tiles at a time
AREAS = {                  # (west, south, east, north)
    "poland": (14.07, 49.00, 24.15, 54.84),
    "warsaw": (20.85, 52.09, 21.28, 52.37),
}
LAYERS = {"terrain": 0, "roads": 1}
USER_AGENT = "bhl-map-tiles/1.0 (BHL hackathon)"
OVERPASS_SERVERS = [
    "https://overpass-api.de/api/interpreter",
    "https://overpass.kumi.systems/api/interpreter",
    "https://overpass.private.coffee/api/interpreter",
]


# ---------------------------------------------------------------- Web Mercator projection
def lon2x(lon):
    return (np.asarray(lon, dtype=np.float64) + 180.0) / 360.0


def lat2y(lat):
    r = np.radians(np.asarray(lat, dtype=np.float64))
    return (1.0 - np.log(np.tan(r) + 1.0 / np.cos(r)) / math.pi) / 2.0


def x2lon(x):
    return np.asarray(x, dtype=np.float64) * 360.0 - 180.0


def y2lat(y):
    return np.degrees(np.arctan(np.sinh(math.pi * (1.0 - 2.0 * np.asarray(y, dtype=np.float64)))))


def meters_per_pixel(lat, z):
    return 156543.03392 * math.cos(math.radians(lat)) / (2 ** z)


def tile_range(bbox, z):
    w, s, e, n = bbox
    m = 2 ** z - 1
    x0 = int(np.clip(math.floor(lon2x(w) * 2 ** z), 0, m))
    x1 = int(np.clip(math.floor(lon2x(e) * 2 ** z), 0, m))
    y0 = int(np.clip(math.floor(lat2y(n) * 2 ** z), 0, m))
    y1 = int(np.clip(math.floor(lat2y(s) * 2 ** z), 0, m))
    return x0, y0, x1, y1


# ---------------------------------------------------------------- elevation model
class DEM:
    """Copernicus GLO-30 from the public AWS bucket, 1x1 degree tiles, cached on disk."""

    URL = "https://copernicus-dem-30m.s3.amazonaws.com/{n}/{n}.tif"

    def __init__(self, cache, keep=4):
        self.cache = Path(cache) / "dem"
        self.cache.mkdir(parents=True, exist_ok=True)
        self.mem = {}                      # LRU: (lat, lon) -> (array, transform) or None
        self.keep = keep

    def prefetch(self, west, south, east, north, threads=6):
        """Download all needed 1x1 degree tiles in parallel before rendering."""
        from concurrent.futures import ThreadPoolExecutor
        cells = [(la, lo) for la in range(math.floor(south), math.floor(north) + 1)
                 for lo in range(math.floor(west), math.floor(east) + 1)]
        todo = [c for c in cells if not (self.cache / f"{self.name(*c)}.tif").exists()
                and not (self.cache / f"{self.name(*c)}.missing").exists()]
        if todo:
            print(f"  downloading {len(todo)} terrain tile(s) ({len(cells)} needed) ...", flush=True)
            with ThreadPoolExecutor(threads) as ex:
                list(ex.map(lambda c: self._file(*c), todo))

    @staticmethod
    def name(lat, lon):
        ns = "N" if lat >= 0 else "S"
        ew = "E" if lon >= 0 else "W"
        return f"Copernicus_DSM_COG_10_{ns}{abs(lat):02d}_00_{ew}{abs(lon):03d}_00_DEM"

    def _file(self, lat, lon):
        n = self.name(lat, lon)
        p = self.cache / f"{n}.tif"
        missing = self.cache / f"{n}.missing"
        if p.exists():
            return p
        if missing.exists():
            return None
        url = self.URL.format(n=n)
        print(f"    {n}", flush=True)
        req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=120) as r, open(p.with_suffix(".part"), "wb") as f:
                while True:
                    block = r.read(1 << 20)
                    if not block:
                        break
                    f.write(block)
        except urllib.error.HTTPError as e:
            if e.code == 404:             # no tile (e.g. sea) - treated as 0 m
                missing.touch()
                return None
            raise SystemExit(f"Cannot download {url}: HTTP {e.code}. Check your connection/proxy.")
        except urllib.error.URLError as e:
            raise SystemExit(f"Cannot download {url}: {e.reason}. Check your internet connection.")
        p.with_suffix(".part").replace(p)
        return p

    def tile(self, lat, lon):
        key = (lat, lon)
        if key in self.mem:
            self.mem[key] = self.mem.pop(key)   # mark as recently used
            return self.mem[key]
        p = self._file(lat, lon)
        result = None
        if p is not None:
            import rasterio
            with rasterio.open(p) as src:
                a = src.read(1).astype(np.float32)
                if src.nodata is not None:
                    a[a == src.nodata] = 0.0
                a[~np.isfinite(a)] = 0.0
                result = (a, src.transform)
        self.mem[key] = result
        while len(self.mem) > self.keep:   # drop the least recently used (~35 MB each)
            self.mem.pop(next(iter(self.mem)))
        return result

    def sample(self, lats, lons):
        """Elevations on a grid: lats (rows) x lons (columns), bilinear interpolation."""
        out = np.zeros((len(lats), len(lons)), dtype=np.float32)
        for la in range(math.floor(lats.min()), math.floor(lats.max()) + 1):
            rmask = (lats >= la) & (lats < la + 1)
            if not rmask.any():
                continue
            for lo in range(math.floor(lons.min()), math.floor(lons.max()) + 1):
                cmask = (lons >= lo) & (lons < lo + 1)
                if not cmask.any():
                    continue
                t = self.tile(la, lo)
                if t is None:
                    continue
                a, tr = t
                h, w = a.shape
                c = np.clip((lons[cmask] - tr.c) / tr.a - 0.5, 0, w - 1.001)
                r = np.clip((lats[rmask] - tr.f) / tr.e - 0.5, 0, h - 1.001)
                c0 = c.astype(np.int64)
                r0 = r.astype(np.int64)
                fc = (c - c0).astype(np.float32)
                fr = (r - r0).astype(np.float32)[:, None]
                g = lambda dr, dc: a[np.ix_(r0 + dr, c0 + dc)]
                v = (g(0, 0) * (1 - fc) + g(0, 1) * fc) * (1 - fr) + (g(1, 0) * (1 - fc) + g(1, 1) * fc) * fr
                out[np.ix_(np.flatnonzero(rmask), np.flatnonzero(cmask))] = v
        return out


# ---------------------------------------------------------------- OSM data
HIGHWAY = {
    "motorway": 0, "motorway_link": 0, "trunk": 0, "trunk_link": 0,
    "primary": 1, "primary_link": 1, "secondary": 1, "secondary_link": 1,
    "tertiary": 2, "tertiary_link": 2, "unclassified": 2, "residential": 2,
    "living_street": 2, "pedestrian": 2, "road": 2, "service": 2,
    "track": 3, "path": 3, "footway": 3, "cycleway": 3, "bridleway": 3, "steps": 3,
}
# class: (width px, dash pattern (on, off) or None)
STYLE = {0: (5, None), 1: (3, None), 2: (1, None), 3: (1, (2, 2)),
         4: (1, (5, 3)), 5: (2, None), 6: (1, None)}
DRAW_ORDER = [5, 6, 3, 4, 2, 1, 0]   # most important drawn on top


def classify(tags):
    h = tags.get("highway")
    if h:
        k = HIGHWAY.get(h)
        if k is None or tags.get("area") == "yes":
            return None
        if h == "service" and tags.get("service"):   # parking aisles, driveways - too small
            return None
        return k
    r = tags.get("railway")
    if r in ("rail", "light_rail", "narrow_gauge") and not tags.get("service"):
        return 4
    wt = tags.get("waterway")
    if wt in ("river", "canal"):
        return 5
    if wt == "stream":
        return 6
    return None


class Lines:
    """All lines in numpy arrays, coordinates in Mercator normalized to [0,1)."""

    def __init__(self, classes, offsets, lons, lats):
        self.cls = np.asarray(classes, dtype=np.uint8)
        self.off = np.asarray(offsets, dtype=np.int64)
        self.x = lon2x(np.asarray(lons, dtype=np.float64))
        self.y = lat2y(np.asarray(lats, dtype=np.float64))
        if len(self.cls):
            s = self.off[:-1]
            self.minx = np.minimum.reduceat(self.x, s)
            self.maxx = np.maximum.reduceat(self.x, s)
            self.miny = np.minimum.reduceat(self.y, s)
            self.maxy = np.maximum.reduceat(self.y, s)
        print(f"  lines: {len(self.cls):,}, points: {len(self.x):,}", flush=True)


class Collector:
    def __init__(self):
        self.cls, self.off, self.lon, self.lat = array("B"), array("q", [0]), array("d"), array("d")

    def add(self, k, pts):
        if len(pts) < 2:
            return
        self.cls.append(k)
        for lo, la in pts:
            self.lon.append(lo)
            self.lat.append(la)
        self.off.append(len(self.lon))

    def done(self):
        return Lines(self.cls, self.off, self.lon, self.lat)


def load_overpass(bbox, cache, json_file=None):
    if json_file:
        elements = json.loads(Path(json_file).read_text(encoding="utf-8"))["elements"]
    else:
        w, s, e, n = bbox
        if (e - w) * (n - s) > 1.0:
            sys.exit("Area too large for the Overpass API. Download a PBF file from Geofabrik and use --pbf.")
        elements, step = [], 0.25
        cells = [(a, b) for a in np.arange(s, n, step) for b in np.arange(w, e, step)]
        for i, (a, b) in enumerate(cells, 1):
            bb = (round(a, 5), round(b, 5), round(min(a + step, n), 5), round(min(b + step, e), 5))
            cp = Path(cache) / "osm" / ("overpass_%s_%s_%s_%s.json" % bb)
            cp.parent.mkdir(parents=True, exist_ok=True)
            if not cp.exists():
                print(f"  downloading roads from Overpass {i}/{len(cells)} ...", flush=True)
                q = ("[out:json][timeout:180];("
                     'way["highway"]({0},{1},{2},{3});'
                     'way["railway"~"^(rail|light_rail|narrow_gauge)$"]({0},{1},{2},{3});'
                     'way["waterway"~"^(river|canal|stream)$"]({0},{1},{2},{3});'
                     ");out body geom;").format(*bb)
                data = urllib.parse.urlencode({"data": q}).encode()
                for attempt in range(8):
                    server = OVERPASS_SERVERS[attempt % len(OVERPASS_SERVERS)]
                    try:
                        req = urllib.request.Request(server, data=data, headers={"User-Agent": USER_AGENT})
                        with urllib.request.urlopen(req, timeout=300) as r:
                            body = r.read()
                        json.loads(body)          # make sure it's a complete answer
                        cp.write_bytes(body)
                        break
                    except (urllib.error.URLError, TimeoutError, ValueError) as ex:
                        code = getattr(ex, "code", None)
                        if code is not None and code < 429 and code != 408:
                            raise SystemExit(f"Overpass error HTTP {code} from {server}")
                        if attempt == 7:
                            raise SystemExit("Overpass servers are not responding. Download a .osm.pbf file "
                                             "from https://download.geofabrik.de and use --pbf instead.")
                        wait = 10 * (attempt + 1)
                        print(f"    {server} failed ({code or ex}), retrying in {wait} s ...", flush=True)
                        time.sleep(wait)
            elements += json.loads(cp.read_text(encoding="utf-8"))["elements"]
    col, seen = Collector(), set()
    for el in elements:
        if el.get("type") != "way" or el["id"] in seen:
            continue
        seen.add(el["id"])
        k = classify(el.get("tags", {}))
        if k is None:
            continue
        col.add(k, [(p["lon"], p["lat"]) for p in el.get("geometry", []) if p])
    return col.done()


def pbf_bbox(pbf):
    """Bounding box stored in the PBF header (Geofabrik files have it), or None."""
    import osmium
    r = osmium.io.Reader(str(pbf), osmium.osm.osm_entity_bits.NOTHING)
    try:
        b = r.header().box()
    finally:
        r.close()
    if not b.valid():
        return None
    return (b.bottom_left.lon, b.bottom_left.lat, b.top_right.lon, b.top_right.lat)


def load_pbf(pbf, bbox):
    try:
        import osmium
    except ImportError:
        sys.exit("The osmium module is missing: pip install osmium")
    if not Path(pbf).exists():
        sys.exit(f"File not found: {pbf}")
    w, s, e, n = bbox if bbox else (-180, -90, 180, 90)
    col = Collector()

    class Handler(osmium.SimpleHandler):
        def way(self, way):
            k = classify(way.tags)
            if k is None:
                return
            pts = []
            for nd in way.nodes:
                if nd.location.valid():
                    pts.append((nd.lon, nd.lat))
            if pts and any(w <= lo <= e and s <= la <= n for lo, la in pts):
                col.add(k, pts)

    print("  reading PBF (this can take 10+ minutes for all of Poland) ...", flush=True)
    Handler().apply_file(str(pbf), locations=True, idx="flex_mem")
    return col.done()


# ---------------------------------------------------------------- rendering
def draw_dashed(draw, x, y, on, off, width, W, H):
    s = np.concatenate([[0.0], np.cumsum(np.hypot(np.diff(x), np.diff(y)))])
    if s[-1] <= 0:
        return
    pad = 4
    seg = ((np.maximum(x[:-1], x[1:]) > -pad) & (np.minimum(x[:-1], x[1:]) < W + pad) &
           (np.maximum(y[:-1], y[1:]) > -pad) & (np.minimum(y[:-1], y[1:]) < H + pad))
    idx = np.flatnonzero(seg)
    if not len(idx):
        return
    period = on + off
    a0 = math.floor(s[idx[0]] / period) * period   # phase counted from the line start -> no seams
    for a in np.arange(a0, s[idx[-1] + 1], period):
        b = min(a + on, s[-1])
        i0, i1 = np.searchsorted(s, a, "right"), np.searchsorted(s, b, "left")
        px = [np.interp(a, s, x), *x[i0:i1], np.interp(b, s, x)]
        py = [np.interp(a, s, y), *y[i0:i1], np.interp(b, s, y)]
        draw.line(list(zip(px, py)), fill=255, width=width)


def render_roads(lines, z, ox, oy, W, H):
    if lines is None or not len(lines.cls):
        return np.zeros((H, W), bool)
    img = Image.new("L", (W, H), 0)
    draw = ImageDraw.Draw(img)
    sc = TILE * 2 ** z
    pad = 8
    sel = np.flatnonzero((lines.maxx * sc >= ox - pad) & (lines.minx * sc <= ox + W + pad) &
                         (lines.maxy * sc >= oy - pad) & (lines.miny * sc <= oy + H + pad))
    if not len(sel):
        return np.zeros((H, W), bool)
    cls = lines.cls[sel]

    def points(i):
        a, b = lines.off[i], lines.off[i + 1]
        return lines.x[a:b] * sc - ox, lines.y[a:b] * sc - oy

    for k in DRAW_ORDER:
        width, dash = STYLE[k]
        ids = sel[cls == k]
        for i in ids:
            x, y = points(i)
            if dash:
                draw_dashed(draw, x, y, dash[0], dash[1], width, W, H)
            else:
                draw.line(list(zip(x.tolist(), y.tolist())), fill=255, width=width,
                          joint="curve" if width > 1 else None)
        if k == 0:   # motorways and expressways as a double line
            for i in ids:
                x, y = points(i)
                draw.line(list(zip(x.tolist(), y.tolist())), fill=0, width=1)
    return np.asarray(img) > 127


BAYER = (np.array([[0, 32, 8, 40, 2, 34, 10, 42], [48, 16, 56, 24, 50, 18, 58, 26],
                   [12, 44, 4, 36, 14, 46, 6, 38], [60, 28, 52, 20, 62, 30, 54, 22],
                   [3, 35, 11, 43, 1, 33, 9, 41], [51, 19, 59, 27, 49, 17, 57, 25],
                   [15, 47, 7, 39, 13, 45, 5, 37], [63, 31, 55, 23, 61, 29, 53, 21]]) + 0.5) / 64


def render_terrain(dem, z, ox, oy, W, H, a):
    sc = TILE * 2 ** z
    lons = x2lon((ox + np.arange(W) + 0.5) / sc)
    lats = y2lat((oy + np.arange(H) + 0.5) / sc)
    h = dem.sample(lats, lons)
    mpp = meters_per_pixel(float(lats.mean()), z)
    sigma = a.smoothing * 30.0 / mpp            # in units of the 30 m model grid
    if gaussian_filter is not None and sigma > 0.3:
        h = gaussian_filter(h, sigma)
    ink = np.zeros((H, W), bool)

    if a.terrain in ("contours", "both"):
        lev = np.floor(h / a.interval).astype(np.int64)
        cont = np.zeros((H, W), bool)
        for horiz in (0, 1):
            p = lev[:, :-1] if horiz else lev[:-1, :]
            q = lev[:, 1:] if horiz else lev[1:, :]
            sl_p = (slice(None), slice(None, -1)) if horiz else (slice(None, -1), slice(None))
            sl_q = (slice(None), slice(1, None)) if horiz else (slice(1, None), slice(None))
            major = (p != q) & (np.maximum(p, q) % a.major_every == 0)
            cont[sl_p] |= (p < q) | major     # line on the lower side of the boundary
            cont[sl_q] |= (q < p) | major     # every n-th contour drawn thicker
        if label is not None and a.min_contour > 0:   # remove small "blobs" caused by model noise
            lab, _ = label(cont, structure=np.ones((3, 3)))
            sizes = np.bincount(lab.ravel())
            sizes[0] = 0
            cont &= sizes[lab] >= a.min_contour
        ink |= cont

    if a.terrain in ("hillshade", "both"):
        gy, gx = np.gradient(h * a.exaggeration, mpp)
        p, q = gx, -gy                                    # slope: east, north
        nz = 1.0 / np.sqrt(1 + p * p + q * q)
        # light from the north-west, 45 degrees above the horizon
        shade = (-p * -0.5 + -q * 0.5 + 1.0 * 0.7071) * nz
        dark = np.clip((0.7071 - shade) / 0.7071 * a.contrast, 0, a.max_shade)
        tx = (ox + np.arange(W)) % 8
        ty = (oy + np.arange(H)) % 8
        ink |= dark > BAYER[np.ix_(ty, tx)]
    return ink


# ---------------------------------------------------------------- file format
"""
FILE FORMAT (little-endian):
  32-byte header:
    0  char[4]  'BHLM'
    4  uint16   version = 1
    6  uint8    zoom
    7  uint8    flags (bit0 = tiles compressed with zlib)
    8  uint16   tile size in px (256)
    10 uint8    layer (0 = terrain, 1 = roads)
    11 uint8    reserved
    12 uint32   x0   - first tile number (XYZ/Google scheme)
    16 uint32   y0
    20 uint32   nx   - number of tiles horizontally
    24 uint32   ny
    28 uint32   reserved
  index: nx*ny entries of 8 bytes: uint32 offset (from file start), uint32 length
         entry for (tx,ty) at position (ty-y0)*nx + (tx-x0); length 0 = empty (white) tile
  data:  tile = 256 rows x 32 bytes, bit 1 = black, most significant bit = leftmost pixel
         (exactly the drawBitmap format of Adafruit GFX / GxEPD2), optionally zlib-compressed.
"""
HEADER = struct.Struct("<4sHBBHBBIIIII")


class Pack:
    def __init__(self, path, z, x0, y0, nx, ny, layer, compress):
        self.f = open(path, "wb")
        self.compress = compress
        self.x0, self.y0, self.nx, self.ny = x0, y0, nx, ny
        self.index = np.zeros((nx * ny, 2), dtype="<u4")
        self.f.write(HEADER.pack(b"BHLM", 1, z, 1 if compress else 0, TILE,
                                 LAYERS[layer], 0, x0, y0, nx, ny, 0))
        self.f.write(self.index.tobytes())
        self.seen = {}
        self.stats = {"tiles": 0, "empty": 0, "unique": 0}

    def add(self, tx, ty, data):
        """data = tile bytes already compressed (or raw) by the worker; None = empty tile."""
        self.stats["tiles"] += 1
        if data is None:
            self.stats["empty"] += 1
            return
        key = hashlib.blake2b(data, digest_size=16).digest()
        if key not in self.seen:
            off = self.f.tell()
            if off + len(data) >= 2 ** 32:
                sys.exit("The file would exceed 4 GB - use a smaller area or enable compression.")
            self.f.write(data)
            self.seen[key] = (off, len(data))
            self.stats["unique"] += 1
        self.index[(ty - self.y0) * self.nx + (tx - self.x0)] = self.seen[key]

    def close(self):
        size = self.f.tell()
        self.f.seek(HEADER.size)
        self.f.write(self.index.tobytes())
        self.f.close()
        self.stats["bytes"] = size
        return self.stats


# ---------------------------------------------------------------- parallel rendering
_W = {}   # per-process state of a worker


def _worker_init(lines, args):
    _W["lines"] = lines
    _W["a"] = args
    _W["dem"] = DEM(args.cache, keep=4) if "terrain" in args.layers else None


def _render_block(job):
    """Renders one block of up to 8x8 tiles; returns {layer: [(tx, ty, bytes or None), ...]}."""
    z, cx, cy, cw, ch, M = job
    a = _W["a"]
    ox, oy = cx * TILE - M, cy * TILE - M
    W, H = cw * TILE + 2 * M, ch * TILE + 2 * M
    images = {}
    if "terrain" in a.layers:
        images["terrain"] = render_terrain(_W["dem"], z, ox, oy, W, H, a)
    if "roads" in a.layers:
        images["roads"] = render_roads(_W["lines"], z, ox, oy, W, H)
    result = {}
    for l, ink in images.items():
        bits = np.packbits(ink[M:M + ch * TILE, M:M + cw * TILE], axis=1)
        tiles = []
        for j in range(ch):
            for i in range(cw):
                t = bits[j * TILE:(j + 1) * TILE, i * (TILE // 8):(i + 1) * (TILE // 8)]
                if not t.any():
                    data = None
                elif a.no_compression:
                    data = t.tobytes()
                else:
                    data = zlib.compress(t.tobytes(), 9)
                tiles.append((cx + i, cy + j, data))
        result[l] = tiles
    return result


# ---------------------------------------------------------------- command: generate
def generate(a):
    if a.bbox:
        bbox = tuple(a.bbox)
    elif a.area:
        bbox = AREAS[a.area]
    elif a.pbf:
        if not Path(a.pbf).exists():
            sys.exit(f"File not found: {a.pbf}")
        try:
            bbox = pbf_bbox(a.pbf)
        except ImportError:
            sys.exit("The osmium module is missing: pip install osmium")
    else:
        sys.exit("Give --pbf FILE, --area or --bbox.")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    cache = Path(a.cache)
    layers = a.layers

    lines = None
    if a.pbf and ("roads" in layers or bbox is None):
        print("Loading roads ...", flush=True)
        lines = load_pbf(a.pbf, bbox)
        if bbox is None:                      # no bbox in the header - take it from the data
            if not len(lines.cls):
                sys.exit("No roads found in the PBF file.")
            bbox = (float(x2lon(lines.minx.min())), float(y2lat(lines.maxy.max())),
                    float(x2lon(lines.maxx.max())), float(y2lat(lines.miny.min())))
    elif "roads" in layers:
        print("Loading roads ...", flush=True)
        lines = load_overpass(bbox, cache, a.osm_json)
    if "roads" not in layers:
        lines = None
    print(f"Area: west {bbox[0]:.4f}, south {bbox[1]:.4f}, east {bbox[2]:.4f}, north {bbox[3]:.4f}",
          flush=True)
    workers = max(1, a.workers or (os.cpu_count() or 2) - 1)

    meta = {"bbox": bbox, "layers": {}, "sources": [
        "Copernicus DEM GLO-30 (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the European Union and ESA",
        "(c) OpenStreetMap contributors, ODbL"]}

    for z in a.zoom:
        x0, y0, x1, y1 = tile_range(bbox, z)
        nx, ny = x1 - x0 + 1, y1 - y0 + 1
        print(f"\nZoom {z}: {nx}x{ny} = {nx * ny:,} tiles, "
              f"approx. {meters_per_pixel((bbox[1] + bbox[3]) / 2, z):.1f} m/px", flush=True)
        packs = {l: Pack(out / f"{l}_z{z}.bin", z, x0, y0, nx, ny, l, not a.no_compression)
                 for l in layers}
        sigma_px = a.smoothing * 30.0 / meters_per_pixel(55, z)
        M = max(16, int(math.ceil(3 * sigma_px)) + 2)   # margin, so there are no seams
        sc = TILE * 2 ** z

        if "terrain" in layers:   # download all terrain first, in parallel
            DEM(cache).prefetch(float(x2lon((x0 * TILE - M) / sc)) - 0.01,
                                float(y2lat(((y1 + 1) * TILE + M) / sc)) - 0.01,
                                float(x2lon(((x1 + 1) * TILE + M) / sc)) + 0.01,
                                float(y2lat((y0 * TILE - M) / sc)) + 0.01)

        jobs = []
        for cy in range(y0, y1 + 1, CHUNK):
            for cx in range(x0, x1 + 1, CHUNK):
                cw, ch = min(CHUNK, x1 + 1 - cx), min(CHUNK, y1 + 1 - cy)
                # sort key: the 1x1 degree terrain cell of the block -> workers reuse loaded terrain
                lon = float(x2lon((cx + cw / 2) * TILE / sc))
                lat = float(y2lat((cy + ch / 2) * TILE / sc))
                jobs.append(((-math.floor(lat), math.floor(lon), cy, cx), (z, cx, cy, cw, ch, M)))
        jobs = [j for _, j in sorted(jobs)]

        print(f"  rendering {len(jobs)} blocks on {workers} CPU core(s) ...", flush=True)
        t0 = time.time()

        def collect(nr, result):
            for l, tiles in result.items():
                for tx, ty, data in tiles:
                    packs[l].add(tx, ty, data)
            if nr % 5 == 0 or nr == len(jobs):
                dt = time.time() - t0
                eta = dt / nr * (len(jobs) - nr)
                print(f"\r  block {nr}/{len(jobs)}  ({dt / 60:.1f} min, ~{eta / 60:.1f} min left)   ",
                      end="", flush=True)

        if workers == 1:
            _worker_init(lines, a)
            for nr, job in enumerate(jobs, 1):
                collect(nr, _render_block(job))
        else:
            from concurrent.futures import ProcessPoolExecutor, as_completed
            with ProcessPoolExecutor(workers, initializer=_worker_init, initargs=(lines, a)) as ex:
                futures = [ex.submit(_render_block, j) for j in jobs]
                for nr, f in enumerate(as_completed(futures), 1):
                    collect(nr, f.result())
        print()
        for l, p in packs.items():
            st = p.close()
            meta["layers"][f"{l}_z{z}.bin"] = {"zoom": z, "x0": x0, "y0": y0, "nx": nx, "ny": ny, **st}
            print(f"  {l}_z{z}.bin: {st['bytes'] / 1e6:.1f} MB, tiles {st['tiles']:,}, "
                  f"empty {st['empty']:,}, unique {st['unique']:,}")
    (out / "map.json").write_text(json.dumps(meta, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"\nDone. Copy the .bin files from '{out}' to the SD card.")


# ---------------------------------------------------------------- command: preview
class Reader:
    """Reference file reader - the same logic to port to the ESP32."""

    def __init__(self, path):
        self.f = open(path, "rb")
        (magic, ver, self.z, flags, ts, self.layer, _, self.x0, self.y0,
         self.nx, self.ny, _) = HEADER.unpack(self.f.read(HEADER.size))
        if magic != b"BHLM" or ts != TILE:
            raise ValueError(f"{path}: not a BHLM tile file")
        self.zlib = bool(flags & 1)

    def tile(self, tx, ty):
        i, j = tx - self.x0, ty - self.y0
        if not (0 <= i < self.nx and 0 <= j < self.ny):
            return None
        self.f.seek(HEADER.size + (j * self.nx + i) * 8)
        off, length = struct.unpack("<II", self.f.read(8))
        if length == 0:
            return None
        self.f.seek(off)
        d = self.f.read(length)
        if self.zlib:
            d = zlib.decompress(d)
        return np.unpackbits(np.frombuffer(d, np.uint8)).reshape(TILE, TILE).astype(bool)


def preview(a):
    d = Path(a.dir)
    files = [d / f"{l}_z{a.zoom}.bin" for l in a.layers if (d / f"{l}_z{a.zoom}.bin").exists()]
    if not files:
        sys.exit(f"No *_z{a.zoom}.bin files in {d}")
    readers = [Reader(p) for p in files]
    sc = TILE * 2 ** a.zoom
    cx, cy = float(lon2x(a.lon)) * sc, float(lat2y(a.lat)) * sc
    lx, ly = int(cx - a.width / 2), int(cy - a.height / 2)
    screen = np.zeros((a.height, a.width), bool)
    for ty in range(ly // TILE, (ly + a.height - 1) // TILE + 1):
        for tx in range(lx // TILE, (lx + a.width - 1) // TILE + 1):
            for r in readers:
                t = r.tile(tx, ty)
                if t is None:
                    continue
                gx0, gy0 = tx * TILE, ty * TILE
                x0, y0 = max(lx, gx0), max(ly, gy0)
                x1, y1 = min(lx + a.width, gx0 + TILE), min(ly + a.height, gy0 + TILE)
                screen[y0 - ly:y1 - ly, x0 - lx:x1 - lx] |= t[y0 - gy0:y1 - gy0, x0 - gx0:x1 - gx0]
    rgb = np.where(screen[..., None], 0, 255).astype(np.uint8).repeat(3, axis=2)
    mx, my = a.width // 2, a.height // 2
    rgb[my - 1:my + 2, mx - 4:mx + 5] = (220, 0, 0)    # position marker
    rgb[my - 4:my + 5, mx - 1:mx + 2] = (220, 0, 0)
    img = Image.fromarray(rgb).resize((a.width * a.scale, a.height * a.scale), Image.NEAREST)
    img.save(a.out)
    print(f"Saved {a.out} ({a.width}x{a.height} px, scale x{a.scale})")


# ---------------------------------------------------------------- CLI
def main():
    ap = argparse.ArgumentParser(description="1-bit map tiles for E-Paper (terrain + roads).")
    sub = ap.add_subparsers(dest="command", required=True)

    g = sub.add_parser("generate", help="generate files for the SD card")
    area = g.add_mutually_exclusive_group()
    area.add_argument("--area", choices=sorted(AREAS), help="predefined area")
    area.add_argument("--bbox", type=float, nargs=4, metavar=("WEST", "SOUTH", "EAST", "NORTH"),
                      help="custom area in degrees (default with --pbf: the whole file)")
    g.add_argument("--zoom", type=int, nargs="+", default=[14],
                   help="zoom level(s) (default 14 = approx. 6 m/px, a 296 px screen ~ 1.7 km)")
    g.add_argument("--layers", nargs="+", choices=list(LAYERS), default=list(LAYERS),
                   help="layers to generate (default: both)")
    g.add_argument("--out", default="sdcard", help="output folder (copy its .bin files to the card)")
    g.add_argument("--cache", default="cache", help="folder for downloaded data")
    g.add_argument("--pbf", help=".osm.pbf file from download.geofabrik.de "
                                 "(alone = map of the whole file, no Overpass download)")
    g.add_argument("--osm-json", help="saved Overpass result (JSON) instead of downloading")
    g.add_argument("--terrain", choices=["contours", "hillshade", "both"], default="contours",
                   help="terrain style (default: contours)")
    g.add_argument("--interval", type=float, default=10.0, help="contour interval in meters (default 10)")
    g.add_argument("--major-every", type=int, default=5, help="every n-th contour is thicker (default 5)")
    g.add_argument("--smoothing", type=float, default=1.0,
                   help="elevation smoothing in 30 m grid cells (0 = off)")
    g.add_argument("--min-contour", type=int, default=40,
                   help="remove contour pieces shorter than this many pixels (noise)")
    g.add_argument("--exaggeration", type=float, default=2.0, help="vertical exaggeration for hillshading")
    g.add_argument("--contrast", type=float, default=3.0, help="hillshading strength")
    g.add_argument("--max-shade", type=float, default=0.45, help="max shade darkness (0-1)")
    g.add_argument("--workers", type=int, default=0,
                   help="number of CPU cores to use (default: all but one)")
    g.add_argument("--no-compression", action="store_true",
                   help="store tiles without zlib (simpler decoding, larger files)")
    g.set_defaults(fn=generate)

    p = sub.add_parser("preview", help="render a screen around a point to PNG")
    p.add_argument("--dir", default="sdcard", help="folder with the .bin files")
    p.add_argument("--lat", type=float, required=True)
    p.add_argument("--lon", type=float, required=True)
    p.add_argument("--zoom", type=int, default=14)
    p.add_argument("--layers", nargs="+", choices=list(LAYERS), default=list(LAYERS))
    p.add_argument("--width", type=int, default=296, help="screen width in px (default 296)")
    p.add_argument("--height", type=int, default=128, help="screen height in px (default 128)")
    p.add_argument("--scale", type=int, default=3, help="PNG magnification (default 3)")
    p.add_argument("--out", default="preview.png", help="output PNG file")
    p.set_defaults(fn=preview)

    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()