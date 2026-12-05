#!/usr/bin/env python3
"""
Mapa ukształtowania terenu dla e-papieru (1-bit, czarno-biała).

Rysuje:
  - poziomice (co --interval m, co 5. pogrubiona + opis wysokości),
  - delikatne cieniowanie stoków (dithering, żeby było widać "rzeźbę"),
  - Twoją pozycję (środek mapy), opcjonalnie cel + linię, azymut i dystans,
  - najwyższy punkt na mapie, strzałkę północy i podziałkę.

Dane wysokościowe: darmowe kafelki Terrarium (AWS Open Data, bez klucza API).

Użycie:
  pip install numpy pillow
  python epaper_teren.py --lat 49.2328 --lon 19.9817                 # Kasprowy Wierch
  python epaper_teren.py --lat 49.2328 --lon 19.9817 --target 49.2194 19.9817
  python epaper_teren.py --demo                                     # bez internetu
Rozdzielczość domyślnie 800x480 (Waveshare 7.5"), zmienisz przez --size.
"""
import argparse
import io
import math
import urllib.request

import numpy as np
from PIL import Image, ImageDraw, ImageFont

TILE = 256
TILE_URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"


# ---------------------------------------------------------------- geometria
def latlon_to_px(lat, lon, z):
    """Współrzędne geograficzne -> globalne piksele Web Mercator na zoomie z."""
    n = TILE * 2 ** z
    x = (lon + 180.0) / 360.0 * n
    s = math.sin(math.radians(lat))
    y = (0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n
    return x, y


def meters_per_px(lat, z):
    return 156543.03392 * math.cos(math.radians(lat)) / 2 ** z


def haversine(lat1, lon1, lat2, lon2):
    r = 6371000.0
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * r * math.asin(math.sqrt(a))


def bearing(lat1, lon1, lat2, lon2):
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dl = math.radians(lon2 - lon1)
    y = math.sin(dl) * math.cos(p2)
    x = math.cos(p1) * math.sin(p2) - math.sin(p1) * math.cos(p2) * math.cos(dl)
    return (math.degrees(math.atan2(y, x)) + 360) % 360


# ---------------------------------------------------------------- dane
def fetch_dem(lat, lon, z, w, h):
    """Skleja kafelki Terrarium wokół punktu i wycina okno w x h (metry n.p.m.)."""
    cx, cy = latlon_to_px(lat, lon, z)
    x0, y0 = int(cx - w / 2), int(cy - h / 2)
    tx0, ty0 = x0 // TILE, y0 // TILE
    tx1, ty1 = (x0 + w) // TILE, (y0 + h) // TILE
    mosaic = np.zeros(((ty1 - ty0 + 1) * TILE, (tx1 - tx0 + 1) * TILE), np.float32)
    for ty in range(ty0, ty1 + 1):
        for tx in range(tx0, tx1 + 1):
            url = TILE_URL.format(z=z, x=tx, y=ty)
            req = urllib.request.Request(url, headers={"User-Agent": "epaper-teren/1.0"})
            with urllib.request.urlopen(req, timeout=20) as r:
                img = np.asarray(Image.open(io.BytesIO(r.read())).convert("RGB"), np.float32)
            elev = img[..., 0] * 256 + img[..., 1] + img[..., 2] / 256 - 32768
            oy, ox = (ty - ty0) * TILE, (tx - tx0) * TILE
            mosaic[oy:oy + TILE, ox:ox + TILE] = elev
    ox, oy = x0 - tx0 * TILE, y0 - ty0 * TILE
    return mosaic[oy:oy + h, ox:ox + w], (x0, y0)


def demo_dem(w, h, seed=7):
    """Syntetyczne góry: kilka szczytów, grzbiet, dolina z potokiem."""
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    z = 900 + 0.25 * yy[::-1]                              # łagodny spadek na południe
    for px, py, amp, sig in [(0.72, 0.28, 900, 0.16), (0.55, 0.18, 650, 0.10),
                             (0.20, 0.30, 500, 0.14), (0.85, 0.70, 380, 0.12),
                             (0.35, 0.75, 250, 0.10)]:
        d2 = ((xx - px * w) ** 2 + (yy - py * h) ** 2) / (sig * w) ** 2
        z += amp * np.exp(-d2)
    valley = np.exp(-((xx - (0.45 * w + 60 * np.sin(yy / 70))) ** 2) / (2 * 35 ** 2))
    z -= 220 * valley * (yy / h)                           # dolina pogłębia się w dół
    noise = rng.normal(0, 1, (h // 40 + 2, w // 40 + 2)).astype(np.float32)
    noise = np.asarray(Image.fromarray(noise).resize((w, h), Image.BICUBIC))
    return z + 25 * noise


# ---------------------------------------------------------------- render
def smooth(a, r, passes=3):
    """Rozmycie ~gaussowskie (3x box blur), sam numpy."""
    a = a.astype(np.float32)
    k = 2 * r + 1
    for _ in range(passes):
        for ax in (0, 1):
            p = np.pad(a, [(r, r) if i == ax else (0, 0) for i in (0, 1)], mode="edge")
            c = np.cumsum(p, axis=ax, dtype=np.float64)
            c = np.insert(c, 0, 0, axis=ax)
            a = ((np.take(c, range(k, c.shape[ax]), axis=ax)
                  - np.take(c, range(0, c.shape[ax] - k), axis=ax)) / k).astype(np.float32)
    return a


def hillshade(dem, mpp, az=315, alt=45):
    gy, gx = np.gradient(dem, mpp)
    slope = np.arctan(np.hypot(gx, gy))
    aspect = np.arctan2(-gx, gy)
    az, alt = math.radians(az), math.radians(alt)
    hs = np.sin(alt) * np.cos(slope) + np.cos(alt) * np.sin(slope) * np.cos(az - aspect)
    return np.clip(hs, 0, 1)


def contour_mask(dem, interval):
    """Piksel jest na poziomicy, gdy sąsiad leży w innym przedziale wysokości."""
    q = np.floor(dem / interval).astype(np.int32)
    m = np.zeros_like(q, bool)
    m[:, 1:] |= q[:, 1:] != q[:, :-1]
    m[1:, :] |= q[1:, :] != q[:-1, :]
    idx = np.zeros_like(m)
    big = np.floor(dem / (interval * 5)).astype(np.int32)
    idx[:, 1:] |= big[:, 1:] != big[:, :-1]
    idx[1:, :] |= big[1:, :] != big[:-1, :]
    idx = idx | np.roll(idx, 1, 0) | np.roll(idx, 1, 1)       # pogrubienie co 5.
    return m, idx


def load_font(size):
    for name in ("DejaVuSans-Bold.ttf", "arialbd.ttf", "Arial Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def label(draw, xy, text, font, anchor="mm"):
    draw.text(xy, text, font=font, fill=0, anchor=anchor, stroke_width=3, stroke_fill=255)


def render(dem, mpp, interval, me_px, target_px=None, info=None):
    h, w = dem.shape
    shade = hillshade(dem, mpp)
    # jasne tło: cień tylko na stromych / zacienionych stokach, reszta biała
    gray = 255 - np.clip((0.62 - shade) * 260, 0, 110)
    img = Image.fromarray(gray.astype(np.uint8), "L").convert("1")   # Floyd–Steinberg
    a = np.array(img, dtype=bool)

    minor, major = contour_mask(dem, interval)
    a[minor | major] = False
    img = Image.fromarray(a.astype(np.uint8) * 255, "L").convert("1")
    d = ImageDraw.Draw(img)
    f_s, f_m = load_font(13), load_font(16)

    # opisy wysokości na pogrubionych poziomicach (rzadka siatka)
    step = 150
    used = []
    ys, xs = np.nonzero(major)
    for y, x in zip(ys[::97], xs[::97]):
        if 30 < x < w - 30 and 30 < y < h - 30 and all(abs(x - u) + abs(y - v) > step for u, v in used):
            v = int(round(dem[y, x] / (interval * 5)) * interval * 5)
            label(d, (x, y), f"{v}", f_s)
            used.append((x, y))

    # najwyższy punkt
    py, px = np.unravel_index(np.argmax(dem), dem.shape)
    d.polygon([(px, py - 9), (px - 8, py + 6), (px + 8, py + 6)], fill=0)
    label(d, (px, py + 18), f"{dem[py, px]:.0f} m", f_m)

    # cel + trasa w linii prostej
    mx, my = me_px
    if target_px is not None:
        tx, ty = target_px
        L = math.hypot(tx - mx, ty - my)
        n = max(int(L // 10), 1)
        d.line([(mx, my), (tx, ty)], fill=255, width=9)            # biały obrys
        for i in range(0, n, 2):                                   # linia przerywana
            x1, y1 = mx + (tx - mx) * i / n, my + (ty - my) * i / n
            x2, y2 = mx + (tx - mx) * (i + 1) / n, my + (ty - my) * (i + 1) / n
            d.line([(x1, y1), (x2, y2)], fill=0, width=4)
        d.rectangle([tx - 8, ty - 8, tx + 8, ty + 8], fill=255, outline=0, width=3)
        d.line([(tx - 8, ty - 8), (tx + 8, ty + 8)], fill=0, width=2)
        d.line([(tx - 8, ty + 8), (tx + 8, ty - 8)], fill=0, width=2)

    # moja pozycja
    d.ellipse([mx - 11, my - 11, mx + 11, my + 11], fill=255, outline=0, width=3)
    d.ellipse([mx - 4, my - 4, mx + 4, my + 4], fill=0)

    # strzałka północy
    nx, ny = w - 34, 40
    d.polygon([(nx, ny - 22), (nx - 11, ny + 12), (nx, ny + 4), (nx + 11, ny + 12)], fill=0)
    label(d, (nx, ny + 26), "N", f_m)

    # podziałka
    for m in (50, 100, 200, 250, 500, 1000, 2000, 5000):
        if m / mpp > w / 6:
            break
    bar = m / mpp
    bx, by = 16, h - 22
    d.rectangle([bx - 4, by - 20, bx + bar + 50, by + 10], fill=255)
    d.rectangle([bx, by, bx + bar, by + 6], outline=0, width=2)
    d.rectangle([bx, by, bx + bar / 2, by + 6], fill=0)
    label(d, (bx + bar + 6, by + 3), f"{m} m" if m < 1000 else f"{m // 1000} km", f_s, "lm")
    d.text((bx, by - 18), f"poziomice co {interval} m", font=f_s, fill=0)

    # panel informacji (wysokość, azymut, dystans, przewyższenie)
    if info:
        lines = info
        tw = max(d.textlength(t, font=f_m) for t in lines) + 16
        d.rectangle([8, 8, 8 + tw, 14 + 22 * len(lines)], fill=255, outline=0, width=2)
        for i, t in enumerate(lines):
            d.text((16, 13 + 22 * i), t, font=f_m, fill=0)
    return img


COMPASS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]


def main():
    ap = argparse.ArgumentParser(description="Mapa terenu na e-papier")
    ap.add_argument("--lat", type=float, default=49.2328)
    ap.add_argument("--lon", type=float, default=19.9817)
    ap.add_argument("--target", type=float, nargs=2, metavar=("LAT", "LON"))
    ap.add_argument("--zoom", type=int, default=14, help="12=duży obszar, 15=szczegóły")
    ap.add_argument("--size", type=int, nargs=2, default=[800, 480], metavar=("W", "H"))
    ap.add_argument("--interval", type=int, default=0, help="co ile m poziomica (0=auto)")
    ap.add_argument("--demo", action="store_true", help="syntetyczny teren, bez internetu")
    ap.add_argument("--out", default="mapa_epaper.png")
    a = ap.parse_args()
    w, h = a.size

    if a.demo:
        dem = demo_dem(w, h)
        mpp = 8.0
        me = (int(w * 0.30), int(h * 0.78))
        tgt = (int(w * 0.72), int(h * 0.28))
        dist = math.hypot(tgt[0] - me[0], tgt[1] - me[1]) * mpp
        brg = (math.degrees(math.atan2(tgt[0] - me[0], me[1] - tgt[1])) + 360) % 360
    else:
        dem, (x0, y0) = fetch_dem(a.lat, a.lon, a.zoom, w, h)
        mpp = meters_per_px(a.lat, a.zoom)
        me = (w // 2, h // 2)
        tgt, dist, brg = None, None, None
        if a.target:
            gx, gy = latlon_to_px(*a.target, a.zoom)
            tgt = (gx - x0, gy - y0)
            dist = haversine(a.lat, a.lon, *a.target)
            brg = bearing(a.lat, a.lon, *a.target)

    # wygładzenie: gładsze poziomice, mniej "szumu" z danych
    dem = smooth(dem, 2)
    rng = float(dem.max() - dem.min())
    interval = a.interval or next(i for i in (5, 10, 20, 25, 50, 100) if rng / i < 45)

    def at(p):
        x, y = int(np.clip(p[0], 0, w - 1)), int(np.clip(p[1], 0, h - 1))
        return float(dem[y, x])

    info = [f"Jesteś: {at(me):.0f} m n.p.m."]
    if tgt is not None:
        inside = 0 <= tgt[0] < w and 0 <= tgt[1] < h
        info.append(f"Cel: {brg:.0f}° {COMPASS[int((brg + 22.5) // 45) % 8]}, "
                    f"{dist / 1000:.2f} km")
        if inside:
            dh = at(tgt) - at(me)
            info.append(f"Przewyższenie: {'+' if dh >= 0 else ''}{dh:.0f} m")
        tgt = tgt if inside else None

    img = render(dem, mpp, interval, me, tgt, info)
    img.save(a.out)
    print(f"Zapisano {a.out} ({w}x{h}, 1-bit, poziomice co {interval} m)")


if __name__ == "__main__":
    main()