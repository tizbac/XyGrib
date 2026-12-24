# AGENTS.md

Guidance for AI agents (and humans) working on this XyGrib fork. Read this before
making changes; it captures the non-obvious structure of the codebase.

## What this is

XyGrib is a Qt6/C++17 GRIB file viewer and forecaster (a fork of zyGrib 8.0.1 /
XyGrib 1.2.7). This fork (`tizbac/XyGrib`) has two defining changes versus upstream:

1. **Qt6 + C++17.** The tree was migrated off Qt5. Do not reintroduce Qt5-only APIs.
2. **Direct download only.** The legacy OpenGribs broker (`grbsrv.opengribs.org`) is
   gone and has been **removed from the code entirely**. All GRIB data is fetched
   straight from upstream providers. There is no broker fallback and no
   `XYGRIB_LOCAL_DOWNLOAD` toggle any more.

## Remotes & branches

- `origin` → `https://github.com/jfarid27/XyGrib.git` (a fork; not the push target)
- `tizbac` → `git@github.com:tizbac/XyGrib.git` (**the working remote**; `master` tracks it)
- Work happens on `master`. Push with `git push tizbac master`.

## Building

Dependencies (Debian/Ubuntu):

```
sudo apt-get install -y cmake g++ qt6-base-dev qt6-tools-dev qt6-tools-dev-tools qt6-svg-dev \
    libproj-dev libnova-dev libopenjp2-7-dev libbz2-dev libaec-dev zlib1g-dev libpng-dev
```

Arch: `base-devel cmake qt6-base qt6-tools qt6-svg libaec proj libnova openjpeg2 bzip2 zlib libpng`.

Windows (MSYS2, UCRT64 flavor): `mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,winpthreads,qt6-base,qt6-tools,qt6-svg,libnova,proj,openjpeg2,libpng,zlib,bzip2,libaec}`,
then `cmake -G Ninja -DCMAKE_PREFIX_PATH="$MSYSTEM_PREFIX"` from an MSYS2 shell.

Configure and build:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Key CMake options: `GNU_PACKAGE` (OFF; ON installs into GNU dirs + desktop/png),
`GEN_TRANSLATIONS` (ON; set OFF to skip Qt Linguist if `qt6-tools-dev` is missing),
`ENABLE_SANITIZER` (clang only).

Notes:
- Qt **>= 6.2** is required (`find_package(Qt6 6.2 COMPONENTS Widgets Core Gui Network
  PrintSupport Xml REQUIRED)`).
- **libaec is optional but load-bearing**: without it, `aecunpack.c` is dropped and DWD
  ICON files (CCSDS / GRIB2 data template 5.42) cannot be decoded. The build only
  *warns*. Always install libaec; CI should assert on it.
- AUTOMOC/AUTOUIC are **deliberately disabled**; moc/uic run via explicit
  `qt_wrap_cpp()` / `qt_wrap_ui()` driven by header/`.ui` lists. **When you add a
  QObject-derived class or a `.ui`, register it in the right `CMakeLists.txt` list**
  (`src/CMakeLists.txt` `XYGRIB_HDRS`/`XYGRIB_SRCS`, `src/GUI/CMakeLists.txt` `GUI_UI`).
- `Version.h` is generated from `cmake/Version.h.in`.

### Verify a change actually compiles

The in-repo `build/` directory may hold a stale cache from another machine. For a clean
check, configure a throwaway build dir:

```
cmake -S . -B /tmp/opencode/xygrib-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/opencode/xygrib-build -j"$(nproc)"
```

A headless smoke test catches Qt string-based `connect()` mismatches (which do **not**
fail the compile):

```
cd /tmp/opencode/xygrib-build/src && QT_QPA_PLATFORM=offscreen timeout 8 ./XyGrib 2>&1 \
  | grep -iE "connect|signal|slot"
```

No output = connections resolved. (rc=124 is just the timeout killing the GUI.)

## Architecture

- `src/main.cpp` — app bootstrap; resolves the data dir, loads translations, starts the
  update check.
- `src/MainWindow.*` — main window, map, projection, menus/toolbar.
- `src/DialogLoadGRIB.*` — the **download dialog**: model/parameter selectors, the two
  progress bars, and the drive of `FileLoaderGRIB`.
- `src/FileLoaderGRIB.*` — the download engine (direct-provider path only).
- `src/GribProvider.h` — the provider interface + `GribRequestParams` struct.
- `src/NoaaNomadsProvider.*`, `src/IconProvider.*` — concrete providers.
- `src/IconGrid.*` — resamples DWD ICON's unstructured icosahedral grid to regular
  lat/lon (nearest-neighbour), fed by CLAT/CLON fields.
- `src/GribReader.*`, `src/Grib2Record.*`, `src/GribRecord.*` — read GRIB into the
  viewer's data model. `GribRecord` maps (center, model, grid) IDs to display names
  (see `DataDefines.h` `DATA_CENTER_MODEL`, `DataQString.cpp`).
- `src/g2clib-1.6.0/` — bundled GRIB2 decoding. `aecunpack.c` adds CCSDS (template
  5.42) via system libaec.
- `src/util/`, `src/map/`, `src/GUI/` — helpers, map/projection, generated UI dialogs.
  These are separate static libs.

### App data / resource paths

There is **no `.qrc`**; everything is loaded from disk at runtime via `Util::pathImg()`
etc., rooted at `GLOB_AppDataDir` (resolved in `src/util/Settings.cpp`
`findAppDataDir()`). This matters for packaging: an AppImage/DMG that bundles `data/`
must land it where `findAppDataDir()` looks, or set the `appDataDir` setting.

### Map rendering (GL canvas)

- `Terrain` keeps all input/projection logic; when a GL context exists it
  delegates painting to `MapGLCanvas` (QOpenGLWidget). The scene is drawn
  from GPU-resident state: coast/border/river fill + strokes, the lon/lat
  grid, the isolines, the meteo vectors (wind/wave/current arrows and the
  covered zone) and the place names (textured quads from a label atlas) are
  **geometry in projection units** placed by four view uniforms
  (`MapGLCanvas::setGeomView`), so panning only moves uniforms: nothing is
  re-projected, re-rasterized or re-uploaded while dragging. The only raster
  layer left is the meteo colormap/label layer, and only when it is active
  (vector fields have none).
- The GL path always uses the **vector GSHHS rings**; the RANGS raster map
  (`selectQualityFor(proj, allowRangs=false)`) is only for the software
  renderer, because a raster base map has to be re-rendered per view change.
- Land is **never culled**: the whole ring set is uploaded and the GPU clips
  it, because clipping a ring to the visible rect (Sutherland-Hodgman) cuts
  straight across it when it leaves and re-enters the view, which left holes
  in the land fill at high zoom. Borders and rivers are culled per segment
  (an exact test, they are not filled). Ring fills are tessellated once per
  cache; `EarCut` uses a uniform vertex grid for the "is any vertex inside
  this ear" test, because the plain O(n^2) scan froze the UI for seconds on
  continent-sized rings (16k points).
- GSHHS coast rings are closed, but borders and rivers are **open polylines**
  (often two points per river): closing those in the GL stroke builder drew
  every river segment twice.
- The isoline lists are handed to the GL caller by `draw_MeteoData_Gridded`
  (`skipIsolines`/`isolinesOut`); it must not delete them afterwards - it did,
  which was a use-after-free that crashed on large GRIB files once the
  allocator reused the memory.
- Panning on cylindrical projections is a pure GPU operation: the textures
  sample at `uv + shift` (the shift accumulates the **negated** screen delta
  of a map point - sign error = dragging moves the map opposite to the
  cursor) and the geometry only changes its view uniforms. Beyond the margin
  the raster layers re-render, and the geometry buffer is re-uploaded only
  when the new view left the uploaded projection-space rect
  (`glGeomU0..glGeomV1`, padded by four margins per side).
- All line work is **instanced**: `src/LineGeometry.h` `LineInstance`
  (x0,y0,x1,y1,rgba,w = 24 B) per segment in projection units, drawn as one
  `glDrawArraysInstanced` with a per-instance stroke width; the old expanded
  six-vertex layout was 240 B/segment. The canvas therefore inherits
  `QOpenGLExtraFunctions`, not `QOpenGLFunctions`.
- The GSHHS rings are kept per polygon in projection units (`Terrain::glGeom`,
  built by `buildGLGeometry`) and tessellated lazily per visible polygon
  (`uploadGLGeometry`), so a pan or a same-detail zoom only moves uniforms.
  **Any new map setting that the meteo painters read has to be added to the
  geometry cache key** (`glGeomKeyMatches`), and anything that discards the
  GL context must call `invalidateGLCaches()` (already done in
  `createGLCanvas`'s `onReady` and `setUseOpenGL`).
- The meteo raster layer is optional: `draw_MeteoData_Gridded(...,
  skipVectors=true, &rasterOut)` leaves the arrows/covered zone to
  `MapDrawer::collectMeteoVectors` (GL segments) and reports whether the
  painter drew anything; when it drew nothing the canvas skips the meteo
  texture entirely (`m_hasMeteo`). The arrow shapes live in
  `GriddedPlotter::windArrowShapes` & co, shared by the painter path and the
  GL collectors, so both draw the same strokes.
- Place names and city dots are collected by `MapDrawer::collectMapLabels`
  (same placement and city-collision test as the painter) and rasterized once
  per string into `Terrain::labelAtlas`, a white-on-transparent texture the
  label quads sample (`LabelInstance`). New strings only extend the atlas.
- The coastline detail level steps up earlier than upstream
  (`GshhsReader::selectBestQuality`: 25 km until `coefremp > 50`, 5 km until
  `> 15`, then 1 km), because with only three GSHHS levels shipped the old
  thresholds made zooming look like nothing changed.
- Profiling: `XYGRIB_GL_PROFILE=1` logs per-phase timings (layer painters,
  uploads, `paintGL`, pan deltas); `XYGRIB_GL_BENCH=1` drives a fixed redraw +
  zoom in/out sequence headlessly (combine with `XYGRIB_GL_HOLD=1` to keep
  the last frame on screen for a screenshot). Numbers under llvmpipe reflect
  the CPU-side phases, not the GPU.
- Fallbacks: startup context probe + a 2.5 s watchdog that flips to the
  classic raster `paintEvent`; `QT_XYGRIB_NO_GL=1` forces raster. The Options
  menu has an **OpenGL map rendering (beta)** toggle (setting
  `mapUseOpenGL`, **default off** while the GPU path is beta) that switches
  renderers at runtime; the watchdog fallback also clears it so the next
  start is software-rendered.
- The canvas requests an explicit **desktop OpenGL 3.3 core** format
  (`mapGLCanvasFormat()`), and that same format is installed as the
  **application default** in `main()` (only when `mapGLContextAvailable()`
  confirms the driver can create it). This is load-bearing, not cosmetic:
  the shaders are `#version 330 core`, a core profile needs a bound VAO,
  and a `QOpenGLWidget` texture can only be composited into the window by
  Qt's own context if both contexts use the same API. Qt's default request
  is an unspecified 2.0 format; Wayland answers it with **OpenGL ES**, so a
  desktop-GL widget inside a GLES-composited window is never shown (map
  black, UI fine, GL init logs look healthy). Mesa on X11 promotes the same
  request to a 4.x core/compat context, which is why the bug looked
  NVIDIA-only. Symptom history: 2.1 context on NVIDIA → shaders failed →
  black; forcing 3.3 core per widget → shaders fine but still black until
  the app default was switched too. If the probe fails, Qt's defaults are
  left alone and the map stays on the raster renderer.
- Crash root cause (found via core dump 2026-12-10): `loadMeteoDataFile`
  spins a nested event loop (LongTaskProgress), so **paint events re-enter
  `Terrain::paintEvent` while the plotter is being rebuilt** — the inner
  paint drew with a half-initialized plotter and crashed in
  `MapDrawer::draw_Cartouche_Gridded`. Reproduces on any QPA (the
  "offscreen-only" theory was wrong; Xvfb/xcb runs hit it too). Guards:
  `m_painting` re-entrancy check in `paintEvent`, `m_loading` flag set for
  the whole load (raster `drawMapScene` and the GL layer rebuild skip the
  meteo layer while it is set), and a null-plotter check in
  `draw_Cartouche_Gridded`. Don't remove them; they are the only thing
  between a progress dialog and a re-entrant paint.

## Direct download / provider system

This is the actively-developed area. How it works:

1. `DialogLoadGRIB::slotBtOK()` calls `FileLoaderGRIB::getGribFile(...)` with the
   dialog's model string and parameter booleans.
2. `getGribFile` → `buildLocalParams` (translates widget flags into
   `GribRequestParams`: `model`, `waveModel`, `cycle`, bbox, `resolution`, `interval`,
   `days`, and the legacy single-letter `atmParams` / `waveParams` alphabet) →
   `startLocalDownload`.
3. `startLocalDownload` asks a provider for the list of URLs, then `fetchNextLocalUrl`
   fetches them **one at a time, sequentially**, concatenating GRIB2 bodies (a GRIB2
   file is a sequence of self-contained messages, so byte-concatenation is valid).
4. `slotLocalStepFinished` is **404-tolerant**: a missing optional field is skipped,
   not fatal (but the leading CLAT/CLON geometry for ICON is never skipped).
5. Progress is emitted via `signalGribDownloadProgress(fileDone, fileTotal,
   fileBytesDone, fileBytesTotal, allBytesDone)` → two bars in the dialog:
   - **Overall** = files done / files total (stable denominator, never goes backwards).
   - **This file** = bytes of the file in flight.
   The old single byte-based bar jumped backwards at every file boundary; do not
   reintroduce a bytes-received/bytes-expected bar with an unstable denominator.

**Retry policy** (`kFetchAttempts` et al. in `FileLoaderGRIB.cpp`): transport-level
failures (connection closed/reset, timeout, DNS, TLS, ...) and server-side
5xx/429 are **not** fatal — the same step (URL + byte range) is retried 10 times
with exponential backoff (1 s doubling, capped at 30 s), each retry announced via
`signalGribSendMessage`. When the budget is exhausted a modal (parented on the
download dialog) offers manual retry or abort. HTTP 404 keeps its skip semantics;
other 4xx stay fatal. The per-step attempt counter resets only in
`fetchNextLocalUrl()`/`startLocalDownload()`, so retries ride the same ramp.

### Provider contract (`src/GribProvider.h`)

A provider implements four pure virtuals: `name()`, `buildUrls(p)` (one URL per step;
**empty list ⇒ "cannot serve"**), `suggestedFileName(p)`, `waveModelFor(p)`. By
convention (not enforced) it also exposes statics `supportedModels()` /
`supportedWaveModels()`, and a `resolveCycle/resolveRun` for publication-lag
handling.

`FileLoaderGRIB::startLocalDownload` resolves the **atmospheric** and the
**wave** component independently via `atmosphericProviderFor()` /
`waveProviderFor()` (function-local singletons in `FileLoaderGRIB.cpp`).
A new atmospheric provider registers in `atmosphericProviderFor`, a new wave
provider in `waveProviderFor` — no other wiring needed.

Index-based providers (ECMWF) additionally override `buildIndexUrls` /
`expandIndex`: the loader fetches the small descriptor files first (resolve
phase, "Resolving field offsets…"), expands each into `GribRangeTask`
byte-range tasks, then downloads those with HTTP `Range` headers. Unpublished
steps 404 and are skipped like unpublished fields.

Data notes:
- DWD wave files are bzip2-compressed; `FileLoaderGRIB::slotLocalStepFinished`
  detects the `BZh` magic and unpacks via libbz2 before concatenation.
- `GribRecord` labels DWD wave models by centre 78 + local model id
  (199=GWAM, 202=EWAM, 203=CWAM), checked **before** the generic
  `idCenter==78 && idGrid==255` ICON branch — raw open-data files carry an
  "unspecified" grid marker (`igdtmpl[2] == 0xFFFFFFFF`), not 255, so the
  old `idGrid==255` conditions were dead code.

### Upstream sources — current feasibility

| Model | Source | Status |
|---|---|---|
| GFS, NAM CONUS/CACBN/Pacific | NOAA NOMADS GRIB filter (server-side crop) | done |
| WW3 | NOAA NOMADS (`filter_gfswave.pl`) | done. GWAM is **not** offered: NOMADS removed `filter_gwam.pl` in 2026-12 (every GWAM URL 404s at the web server); the reader still labels already-downloaded GWAM files (local model 199). |
| ICON, ICON-EU, ICON-D2 | DWD open data `v1` native-icosahedral (+ libaec) | done — D2 runs 3-hourly, no 925 hPa |
| ICON-2I | ItaliaMeteo/ARPAE `meteohub.agenziaitaliameteo.it` | done — `ItaliaMeteoProvider`: regular 0.025 x 0.02 deg Italy/central Mediterranean, runs 00/12Z, hourly to +72 h; one whole-domain file per parameter/level containing every step (~85 MB), so no crop and URLs deduplicate; pressure levels exposed are 500/700/850/925 hPa (upstream also has 250/1000, not displayed). `GribRecord` centre-80 branch converts FI m²/s²→gpm and normalizes CLCT/CAPE/CIN levels |
| EWAM, CWAM | DWD open data `weather/maritime/wave_models/` (`.grib2.bz2`) | done — `DwdWaveProvider`; bzip2 unpacked in `FileLoaderGRIB` |
| ECMWF | ECMWF open data `data.ecmwf.int/forecasts/...` | done — `EcmwfProvider`: 0.25 deg only; per-step files (~100 MB, all params) are pulled field-by-field via `.index` + HTTP byte ranges (two-phase resolve in `FileLoaderGRIB`); CCSDS via libaec; ECMWF-local parameter codes mapped centre-98-only in `Grib2Record` with unit rescaling (precip m→kg/m², cloud fraction→%) |
| Arpege, Arpege-EU, Arome 0.025° | Météo-France "API Ciblée" WCS (`public-api.meteofrance.fr`) | done — `MeteoFranceProvider`: free-account API key entered via the download dialog's **API keys...** button (setting `mfApiKey`, sent as `apikey` query param). Catalogue-driven: `GetCapabilities` is the index; only coverage ids that exist are requested, so name-vocabulary drift degrades to skipped fields, not 404s. **Untested against a live authenticated response** — first real download with a valid key is the acceptance test; pressure-subset unit (Pa vs hPa) is the most likely fix point. |

**ICON mirrors (researched 2026-12): none usable — do not re-add a mirror
selector without a live raw-GRIB source.** dynamical.org / Source Cooperative
(`data.source.coop/dynamical/dwd-icon-grib`) archived raw GRIB2 (bzip2, copied
unmodified from DWD, ICON-EU regular-lat-lon, 00/06/12/18Z runs, no pressure
levels) and claimed four updates per day — but the archive **froze at
2026-12-03**, when DWD retired that legacy feed (the old
`/weather/nwp/icon-eu/grib/` tree is gone; only the v1 native tree remains).
dynamical's live ICON-EU product is Icechunk/UGrid **Zarr**
(`stac.dynamical.org`), which XyGrib cannot read; Open Climate Fix's
Hugging Face copy is Zarr too; Open-Meteo is a JSON API. No other service
redistributes operational ICON as GRIB2 files (checked against the IEA Wind
Task 51 free-NWP list). DWD's ~320 kbit/s throttle on long runs is therefore
server-side and unavoidable client-side; the download dialog and README say so.

The old all-or-nothing `supports()` hazard is gone: with atm/wave resolved
independently, GFS + EWAM fetches NOMADS atmosphere + DWD waves. A part with
no provider (e.g. ECMWF atmosphere today) aborts the request with a clear
error naming the missing piece.

## Conventions

- C++17, Qt6. Prefer `QString::asprintf` over `QString::sprintf`;
  `QFontMetrics::horizontalAdvance` over `width`; `Qt::MiddleButton` over `MidButton`;
  `QNetworkReply::errorOccurred` over `error`; `QMouseEvent::position()` over `x()/y()`.
- Network requests go through `Util::makeNetworkRequest(url)` (sets the User-Agent).
- Match the surrounding indentation exactly (the tree mixes tabs and spaces; edit tools
  require byte-exact `oldString`).
- Commit messages: imperative subject ≤ ~72 chars, then a blank line and a body that
  explains *why*. Group related work; keep each commit buildable.
- Translations live in `data/tr/*.ts` (+ committed `.qm`). Stale contexts for removed
  code are harmless; regenerate with the `translations_update` target if needed. The
  `GEN_TRANSLATIONS` glob only covers `src/`, not `src/GUI|map|util`.

## Packaging / CI

- `.github/workflows/ci.yml` — compile + offscreen smoke test on push/PR
  (ubuntu-24.04, Qt6 from apt).
- `.github/workflows/release.yml` — on `v*` tags, builds and publishes a
  GitHub **prerelease** via `gh`:
  - **.deb**: CPack (`cpack -G DEB`) from a `GNU_PACKAGE=ON` build installed
    under `/usr`; dpkg-shlibdeps fills in the dependencies. Built twice —
    on ubuntu-24.04 (`...-Linux-ubuntu2404.deb`) and in a `debian:trixie`
    container (`...-Linux-debian13.deb`) — so dependency versions resolve
    natively on both distros.
  - **AppImage**: `packaging/appimage/build-appimage.sh` (linuxdeploy +
    linuxdeploy-plugin-qt; the script points `QMAKE` at qmake6 on multi-Qt
    hosts). It also bundles a matched `libssl.so.3`/`libcrypto.so.3` pair:
    Qt's OpenSSL backend dlopen()s them at runtime, so ldd-based deployment
    never sees the dependency, and a system libssl of a different OpenSSL
    version then breaks TLS ("TLS initialization failed" on every download).
  - **Arch package**: `packaging/arch/PKGBUILD` via makepkg in an
    archlinux container.
  - **Windows MSI**: MSYS2 **UCRT64** (MinGW GCC + Qt6 + every dependency
    from pacman; the MINGW64 flavor is deprecated and its sync DB no longer
    carries libnova/proj/libaec/qt6-tools). `windeployqt` deploys Qt, then
    `packaging/windows/collect_dlls.sh` walks the PE import tables and
    copies the transitive non-Qt DLLs (PROJ drags in curl/sqlite/tiff/...).
    WiX 3 then runs on the host (pwsh): `packaging/windows/generate_wxs.py`
    renders the .wxs from the staged files — Product/Upgrade GUIDs are fixed
    constants, keep them stable. Plain MSVC is not an option: there is no
    x64 libnova for it (no vcpkg port either).
- The old Qt5-era installer machinery (`linux-create-installer.sh`,
  `*-deploy-and-installer.sh`, `mac-*`, `appveyor.yml`, `.travis.yml`,
  `linux_build_appimage.sh`) is stale relic; `debian/` is kept for
  reference but CI builds the deb with CPack, not dpkg-buildpackage.
- Nothing is code-signed yet (RC): no Authenticode cert, no GPG key.
- System/AppImage layout relies on `Settings::findAppDataDir()` finding
  `data/` next to the executable (`<exedir>/../share/openGribs/XyGrib`,
  then `<exedir>/data`), before falling back to user-writable locations.

## Gotchas

- **Never run text tools (`expand`, `sed -i`, formatters) over `data/`.**
  The 2026-12-10 indentation commit ran `expand` over the tree and
  silently corrupted the six binary `data/maps/gshhs/wdb_borders_*.b` /
  `wdb_rivers_*.b` files (0x09 bytes at "line starts" became spaces),
  shipping broken coast data in rc9–rc14: the WDB reader then parsed a
  garbage point count and hung allocating (brk spam) at startup. Restored
  from the pre-indentation baseline in rc15; the polygon constructors
  now bound `n` (≤ 50 M) and bail out on EOF so corrupt/truncated data
  degrades to skipped polygons instead of a hang. If you ever normalize
  whitespace again, exclude `data/` and verify binaries with `cmp`.

- `main.cpp` sets organization `openGribs` / domain `opengribs.org`; changing it moves
  users' settings INI path. Leave it alone unless intentional.
- The update check now hits `api.github.com/repos/tizbac/XyGrib/releases/latest`
  (pre-release suffixes stripped). It runs at startup; failures are swallowed.
- `data/img/Thumbs.db` and `src/GUI/GribLoadDialog.ui` (unreferenced) are checked in but
  dead.
- The in-repo `build/` dir is gitignored (`build*`) and may be stale; use a `/tmp` build
  dir for clean verification.