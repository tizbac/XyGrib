#!/usr/bin/env python3
"""Automated screenshot checks for the map renderers.

The application captures its Terrain widget to a PNG when
XYGRIB_SCREENSHOT_FILE is set (see src/main.cpp).  This script drives that
hook under Xvfb + software OpenGL for both the raster and the OpenGL map
rendering paths and checks the regressions the screenshots guard:

  * OpenGL wind colour map is actually drawn (the skipColorMap inversion bug),
  * OpenGL temperature map is coloured, not black (unallocated GL texture),
  * Antarctica is filled completely in OpenGL (diagonal-cut EarCut bug),
  * OpenGL and raster renderings stay broadly similar.

Only Python's standard library is used.  Pixel checks are deliberately
semantic/threshold-based instead of pixel-exact baselines, so they stay valid
across Qt, font and Mesa versions.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
FIXTURE = REPO_ROOT / "tests" / "fixtures" / "synthetic.grib"


def read_png(path):
    """Decode an 8-bit non-interlaced RGB/RGBA PNG into raw bytes."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise RuntimeError(f"{path}: not a PNG file")
    pos = 8
    width = height = color_type = None
    idat = bytearray()
    while pos + 8 <= len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(
                ">IIBBBBB", chunk
            )
            if bit_depth != 8 or interlace != 0 or color_type not in (2, 6):
                raise RuntimeError(
                    f"{path}: unsupported PNG format (depth {bit_depth}, "
                    f"type {color_type}, interlace {interlace})"
                )
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    if width is None or color_type is None:
        raise RuntimeError(f"{path}: missing PNG header")
    bpp = 3 if color_type == 2 else 4
    raw = zlib.decompress(bytes(idat))
    stride = width * bpp
    if len(raw) != height * (stride + 1):
        raise RuntimeError(f"{path}: unexpected decompressed PNG size")
    out = bytearray(height * stride)
    prev = bytearray(stride)
    idx = 0
    for y in range(height):
        ftype = raw[idx]
        idx += 1
        line = bytearray(raw[idx:idx + stride])
        idx += stride
        if ftype == 1:  # Sub
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 0xFF
        elif ftype == 2:  # Up
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 0xFF
        elif ftype == 3:  # Average
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 0xFF
        elif ftype == 4:  # Paeth
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                if pa <= pb and pa <= pc:
                    pr = a
                elif pb <= pc:
                    pr = b
                else:
                    pr = c
                line[x] = (line[x] + pr) & 0xFF
        elif ftype != 0:
            raise RuntimeError(f"{path}: unsupported PNG filter {ftype}")
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return width, height, bpp, out


def region_stats(png, x0f, y0f, x1f, y1f, step=2):
    """Mean RGB and vivid fraction in a fractional rectangle."""
    width, height, bpp, data = png
    x0 = max(0, int(x0f * width))
    x1 = min(width, int(x1f * width))
    y0 = max(0, int(y0f * height))
    y1 = min(height, int(y1f * height))
    sr = sg = sb = 0
    n = 0
    vivid = 0
    for y in range(y0, y1, step):
        row = y * width * bpp
        for x in range(x0, x1, step):
            off = row + x * bpp
            r, g, b = data[off], data[off + 1], data[off + 2]
            sr += r
            sg += g
            sb += b
            n += 1
            mx = max(r, g, b)
            if mx - min(r, g, b) > 60 and mx > 120:
                vivid += 1
    return (sr / n, sg / n, sb / n), vivid / n


def image_fractions(png, step=2):
    """Overall vivid and dark pixel fractions."""
    width, height, bpp, data = png
    vivid = dark = total = 0
    for y in range(0, height, step):
        row = y * width * bpp
        for x in range(0, width, step):
            off = row + x * bpp
            r, g, b = data[off], data[off + 1], data[off + 2]
            total += 1
            mx = max(r, g, b)
            if mx - min(r, g, b) > 60 and mx > 120:
                vivid += 1
            if (r + g + b) / 3.0 < 40:
                dark += 1
    return vivid / total, dark / total


def compare_images(a, b, step=2):
    """Fraction of pixels matching within 45/255 and mean max-channel diff."""
    wa, ha, bppa, da = a
    wb, hb, bppb, db = b
    if (wa, ha) != (wb, hb):
        raise AssertionError(f"image sizes differ: {wa}x{ha} vs {wb}x{hb}")
    n = 0
    match = 0
    total_diff = 0
    for y in range(0, ha, step):
        rowa = y * wa * bppa
        rowb = y * wb * bppb
        for x in range(0, wa, step):
            oa = rowa + x * bppa
            ob = rowb + x * bppb
            d = max(
                abs(da[oa] - db[ob]),
                abs(da[oa + 1] - db[ob + 1]),
                abs(da[oa + 2] - db[ob + 2]),
            )
            total_diff += d
            if d <= 45:
                match += 1
            n += 1
    return match / n, total_diff / n


def capture(app, data_dir, out_png, args, timeout=40):
    home = tempfile.mkdtemp(prefix="xygrib-shot-")
    env = os.environ.copy()
    env.update(
        {
            "HOME": home,
            "XDG_CONFIG_HOME": os.path.join(home, ".config"),
            "XDG_DATA_HOME": os.path.join(home, ".local", "share"),
            "QT_QPA_PLATFORM": "xcb",
            "LIBGL_ALWAYS_SOFTWARE": "1",
            "XYGRIB_SCREENSHOT_FILE": str(out_png),
            "XYGRIB_SCREENSHOT_DELAY_MS": "1600",
        }
    )
    cmd = [
        "xvfb-run",
        "-a",
        "-s",
        "-screen 0 1024x768x24",
        str(app),
        "-Ini:appDataDir=" + str(data_dir),
        "-Ini:gshhsExtraMapsPrompted=true",
        "-Ini:appLanguage=en",
        "-Ini:showDarkSkin=false",
        "-Ini:checkUpdates=false",
        "-Ini:showBoardPanel=false",
        "-Ini:showMETARs=false",
        "-Ini:showPOIs=false",
        "-Ini:showColorScale=false",
        "-Ini:showLonLatGrid=false",
        "-Ini:showCountriesBorders=false",
        "-Ini:showRivers=false",
        "-Ini:showCountriesNames=false",
        "-Ini:showCitiesNamesLevel=0",
        "-Ini:showIsobars=false",
        *args,
    ]
    try:
        try:
            result = subprocess.run(
                cmd,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                timeout=timeout,
            )
        except subprocess.TimeoutExpired as exc:
            log = exc.stdout or ""
            if isinstance(log, bytes):
                log = log.decode("utf-8", "replace")
            raise RuntimeError(
                f"capture timed out for {out_png.name}:\n{log[-4000:]}"
            ) from exc
    finally:
        shutil.rmtree(home, ignore_errors=True)
    log = result.stdout or ""
    out_png.with_suffix(".log").write_text(log)
    if result.returncode != 0:
        raise RuntimeError(
            f"capture failed for {out_png.name} (rc={result.returncode}):\n{log[-4000:]}"
        )
    if not out_png.exists():
        raise RuntimeError(
            f"capture produced no file for {out_png.name}:\n{log[-4000:]}"
        )
    return log


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", required=True, help="path to the XyGrib binary")
    parser.add_argument(
        "--output-dir",
        default=str(Path.cwd() / "screenshot-tests"),
        help="where to keep captured PNGs and logs",
    )
    parser.add_argument(
        "--data-dir",
        default=str(REPO_ROOT),
        help="application data directory (contains data/)",
    )
    args = parser.parse_args()

    app = Path(args.app).resolve()
    data_dir = Path(args.data_dir).resolve()
    out_dir = Path(args.output_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    if shutil.which("xvfb-run") is None:
        print("ERROR: xvfb-run is required for the screenshot tests")
        return 2
    if not FIXTURE.exists():
        print(f"ERROR: missing GRIB fixture {FIXTURE}")
        return 2

    common_grib = [
        "-Ini:autoZoomOnGribArea=true",
        str(FIXTURE),
    ]
    wind_args = common_grib + [
        "-Ini:showWindArrows=true",
        "-Ini:colorMapData=250;105;10",  # GRB_PRV_WIND_XY2D, 10 m
    ]
    temp_args = common_grib + [
        "-Ini:showWindArrows=false",
        "-Ini:colorMapData=11;105;2",  # GRB_TEMP, 2 m
    ]
    antarctica_args = [
        "-Ini:projectionId=0",
        "-Ini:projectionCX=0",
        "-Ini:projectionCY=-80",
        "-Ini:projectionScale=10",
        "-n",
    ]

    shots = {}
    failures = []

    def run_case(name, extra, expect_gl):
        png_path = out_dir / f"{name}.png"
        if png_path.exists():
            png_path.unlink()
        print(f"[capture] {name}")
        log = capture(app, data_dir, png_path, extra)
        if expect_gl and "MapGLCanvas: GL init ok" not in log:
            raise AssertionError(
                f"{name}: OpenGL canvas did not initialise; the GL test would "
                f"silently run on the raster fallback"
            )
        shots[name] = read_png(png_path)

    def check(label, fn):
        try:
            fn()
            print(f"[ok] {label}")
        except AssertionError as exc:
            failures.append(f"{label}: {exc}")
            print(f"[FAIL] {label}: {exc}")

    try:
        run_case("wind_gl", ["-Ini:mapUseOpenGL=true"] + wind_args, True)
        run_case("wind_raster", ["-Ini:mapUseOpenGL=false"] + wind_args, False)
        run_case("temp_gl", ["-Ini:mapUseOpenGL=true"] + temp_args, True)
        run_case("temp_raster", ["-Ini:mapUseOpenGL=false"] + temp_args, False)
        run_case("antarctica_gl", ["-Ini:mapUseOpenGL=true"] + antarctica_args, True)
        run_case("antarctica_raster", ["-Ini:mapUseOpenGL=false"] + antarctica_args, False)
    except (AssertionError, RuntimeError) as exc:
        print(f"[FAIL] capture: {exc}")
        return 1

    def check_wind(mode):
        def fn():
            png = shots[f"wind_{mode}"]
            nw, _ = region_stats(png, 0.24, 0.13, 0.44, 0.38)
            se, _ = region_stats(png, 0.58, 0.61, 0.78, 0.88)
            vivid, _ = image_fractions(png)
            # The synthetic wind field is strong NW (green) and SE (yellow/
            # orange).  Without the colour map both patches show only the
            # muted sea/beige base map.
            if not (nw[1] - nw[0] > 60 and nw[1] - nw[2] > 60):
                raise AssertionError(f"NW patch is not green: RGB {nw}")
            if not (se[0] - se[2] > 100 and se[0] > 170):
                raise AssertionError(f"SE patch is not warm/orange: RGB {se}")
            if vivid < 0.35:
                raise AssertionError(f"colour map too sparse (vivid={vivid:.3f})")
        return fn

    def check_temp(mode):
        def fn():
            png = shots[f"temp_{mode}"]
            nw, _ = region_stats(png, 0.24, 0.13, 0.44, 0.38)
            se, _ = region_stats(png, 0.58, 0.61, 0.78, 0.88)
            _, dark = image_fractions(png)
            # Warm NW (yellow) and cold SE (cyan/blue) temperature colours.
            if not (nw[0] > 180 and nw[1] > 180 and nw[2] < 80):
                raise AssertionError(f"NW patch is not warm yellow: RGB {nw}")
            if not (se[2] - se[0] > 100 and se[2] > 150 and se[1] > 120):
                raise AssertionError(f"SE patch is not cold cyan/blue: RGB {se}")
            if dark > 0.02:
                raise AssertionError(f"too many dark pixels ({dark:.3f}); black map?")
        return fn

    def check_antarctica(mode):
        def fn():
            width, height, bpp, data = shots[f"antarctica_{mode}"]
            # Centre latitude -80, scale 10 => rows 50%..72% of the height cut
            # through the interior of Antarctica (full-width land in both
            # renderers) and must be solid land, not the diagonal-cut sea
            # wedge of the old EarCut bug.
            y0 = int(0.50 * height)
            y1 = int(0.72 * height)
            land = total = 0
            for y in range(y0, y1):
                row = y * width * bpp
                for x in range(width):
                    off = row + x * bpp
                    r, g, b = data[off], data[off + 1], data[off + 2]
                    if abs(r - 214) <= 12 and abs(g - 210) <= 12 and abs(b - 186) <= 12:
                        land += 1
                    total += 1
            frac = land / total
            if frac < 0.95:
                raise AssertionError(
                    f"Antarctica interior not filled ({frac:.3f} land pixels)"
                )
        return fn

    def check_similarity(a, b):
        def fn():
            match, mean_diff = compare_images(shots[a], shots[b])
            if match < 0.70 or mean_diff > 35.0:
                raise AssertionError(
                    f"renderers diverged: match={match:.3f}, mean_diff={mean_diff:.1f}"
                )
        return fn

    check("wind colour map (GL)", check_wind("gl"))
    check("wind colour map (raster)", check_wind("raster"))
    check("temperature map (GL)", check_temp("gl"))
    check("temperature map (raster)", check_temp("raster"))
    check("Antarctica fill (GL)", check_antarctica("gl"))
    check("Antarctica fill (raster)", check_antarctica("raster"))
    check("wind GL/raster similarity", check_similarity("wind_gl", "wind_raster"))
    check("temperature GL/raster similarity", check_similarity("temp_gl", "temp_raster"))

    if failures:
        print(f"\n{len(failures)} screenshot check(s) failed:")
        for failure in failures:
            print("  -", failure)
        return 1
    print("\nAll screenshot regression checks passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
