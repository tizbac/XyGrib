# Building XyGrib with direct GRIB download

XyGrib used to fetch GRIB data through the OpenGribs broker
(`grbsrv.opengribs.org`). That broker lost its dataset backend in September 2026 and
has been removed from the code entirely: XyGrib now fetches straight from upstream
providers, with no broker and no server of its own in the loop.

## Quick start

```
# Debian / Ubuntu
sudo apt-get install -y cmake g++ qt6-base-dev qt6-tools-dev qt6-tools-dev-tools \
                        libproj-dev libnova-dev libopenjp2-7-dev libbz2-dev \
                        libaec-dev zlib1g-dev libpng-dev

# Arch Linux / Manjaro
sudo pacman -S --needed base-devel cmake qt6-base qt6-tools libaec \
                        proj libnova openjpeg2 bzip2 zlib libpng

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

./build/src/XyGrib
```

That is all. The configure step needs no extra flags once the packages above are present.
`libaec` is required because DWD ICON uses CCSDS (GRIB2 data template 5.42) compression.

## How a download runs

Every request goes to the upstream provider(s) that serve the selected model. A provider
turns the request into a list of per-step URLs; XyGrib fetches them one at a time and
concatenates the GRIB2 messages into a single file. There is no broker and no toggle —
the old `XYGRIB_LOCAL_DOWNLOAD` environment variable and `downloadLocal` setting are gone.

The download dialog shows two progress bars: an **Overall** bar that counts files
(a stable denominator that only moves forward) and a **This file** bar that tracks the
bytes of the file currently in flight.

## Models

| Model | Direct download | Notes |
|---|---|---|
| GFS 0.25 / 0.50 / 1.0 | yes | NOAA NOMADS GRIB filter |
| NAM CONUS / CACBN / Pacific | yes | NOAA NOMADS |
| WW3, GWAM | yes | wave fields, same host |
| ICON (global) | yes | DWD open data, hourly; +180 h on 00/12Z runs, +120 h on 06/18Z runs |
| ICON-EU | yes | DWD open data, hourly to +120 h |
| ICON-D2 | yes | DWD open data, 2.2 km central Europe, runs every 3 h, hourly to +48 h; no 925 hPa level |
| ICON-2I | yes | ItaliaMeteo/ARPAE open data, Italy and central Mediterranean on a regular 0.025 x 0.02 deg grid, runs 00/12Z, hourly to +72 h. One whole-domain file per parameter/level holds every forecast step (~85 MB per file), so there is no server-side crop; pressure levels are 500/700/850/925 hPa (upstream also publishes 250/1000 hPa, which the viewer does not display) |
| EWAM | yes | DWD open-data waves, Europe 0.05x0.1 deg, runs 00/12Z, hourly to +78 h |
| CWAM | yes | DWD open-data waves, German Bight ~900 m, runs 00/12Z, hourly to +78 h |
| ECMWF | yes | ECMWF open data 0.25 deg, runs 00/06/12/18Z; per-step files hold every public parameter (~100 MB), so fields are pulled individually via the `.index` byte-range descriptors |
| Arpege 0.25, Arpege-EU 0.1, Arome 0.025 | yes, needs a free API key | Météo-France "API Ciblée" WCS: server-side bbox crop, one GRIB2 per field/step. Register at portail-api.meteofrance.fr, subscribe to the model APIs, paste the key via the download dialog's **API keys...** button |

DWD wave files are bzip2-compressed (`.grib2.bz2`); the downloader decompresses
them in memory (libbz2) before concatenation, so saved files stay plain GRIB.

The atmospheric and the wave component of a request are resolved independently,
so e.g. GFS + EWAM (NOMADS + DWD) or ICON-D2 + WW3 (DWD + NOMADS) both work.
A combination with no provider for one part reports a clear error instead of
half-downloading.

The requested forecast horizon is not artificially capped: ICON steps beyond a
run's published range simply return 404 and are skipped, so the rest of the
download still completes.

## Why this works without a broker

ItaliaMeteo/ARPAE publishes ICON-2I (centre 80, generating process 62) on a regular
lat/lon grid over Italy and the central Mediterranean, so no client-side resampling is
needed. The upstream tree stores one whole-domain GRIB2 file per parameter and level
with every hourly forecast step already concatenated inside, so the provider requests
one file per selected field and deduplicates URLs; it cannot crop by area or step.
`GribRecord` normalizes centre-80 fields for the viewer: total cloud is moved from the
surface to the whole-atmosphere level, CAPE/CIN multi-layer surface codes become
surface fields, and isobaric geopotential (FI, m²/s²) is converted to geopotential
height in metres.

NOAA NOMADS crops by bounding box, parameter **and** level server-side:
`filter_gfs_<res>.pl` for GFS and NAM, and `filter_gfswave.pl` / `filter_gwam.pl` for
waves. The provider builds one URL per forecast step; the results are concatenated. A
GRIB2 file is a sequence of self-contained messages, so byte concatenation yields a
valid multi-message file, the same shape the reader already handles on load.

DWD retired the regular lat/lon ICON trees. The free source is now the `v1`
native-icosahedral distribution, with one URL per parameter, level and forecast step.
The client fetches the matching `CLAT` / `CLON` coordinate fields once, decodes the
values, resamples them onto a regular lat/lon grid with a nearest-neighbour lookup, and
then feeds the existing Grib2Record pipeline. DWD's CCSDS compression is decoded by the
bundled g2clib using the system `libaec`. This happens entirely on the client; the only
network requests are the ordinary DWD per-field URLs.

ECMWF open data is the mirror image of that problem: one file per (run, step) holds
*every* public parameter (~100 MB at 0.25 deg) with no server-side cropping. Each file
has a small text `.index` companion listing every field's byte range, so the provider
resolves first (one 40 KB index per step) and then downloads only the requested fields
as HTTP byte-range requests — typically a few MB per step instead of 100. The files are
CCSDS-packed (decoded by g2clib's libaec path) and use ECMWF-local parameter codes;
`Grib2Record` maps those for centre 98 only (1-193 total precipitation in metres,
6-192/6-195 cloud cover as fractions, 1-254 snow depth, 3-0 MSL pressure) and rescales
precipitation to kg/m² and cloud cover to percent, which is what the rest of the app
expects.

## Verifying a download

The reader, not the downloader, decides whether a file is usable, so check with
XyGrib's own code. A file is good when the reader reports records, dates and a sane
zone, and the expected parameters resolve to varying values:

```
# after a direct download, inspect what the reader actually stored
./dump_codes path/to/your.grb
```

Minimum acceptance for a GFS + WW3 request: `ok=yes`, a non-zero record count, more
than one forecast date, the requested bounding box echoed back, and wind, MSL pressure
and wave fields all resolving with `min != max`. For ICON, also check that the model is
shown as `DWD-ICON` / `DWD-ICON-EU Nest` and that the coloured map covers the expected
domain.

## Troubleshooting

**Configure fails with `Unknown CMake command "qt_create_translation"`.**
`Qt6LinguistToolsConfig.cmake` is missing. It ships in `qt6-tools-dev`, which is a
*different package* from `qt6-tools-dev-tools`. The `-tools` package provides the
`lrelease` / `lupdate` binaries; the non-`-tools` one provides the CMake config. Both
are needed:

```
sudo apt-get install -y qt6-tools-dev qt6-tools-dev-tools
```

On Arch Linux / Manjaro both are provided by `qt6-tools`. Alternatively, configure
with `-DGEN_TRANSLATIONS=OFF` to skip translations entirely.

**Configure fails with a missing `libaec` / `szlib.h`.**
Install the development package (`libaec-dev` on Debian/Ubuntu, `libaec` on Arch).
DWD ICON files cannot be decoded without it.

**Download reports "Upstream returned no GRIB data".**
The requested forecast cycle is not published yet. The server answers a non-200 with an
HTML body in that case, which the client detects by checking for the `GRIB` magic rather
than trusting the status code. GFS/NAM cycles run 00/06/12/18 UTC with roughly a 3.5-5 h
publication lag; DWD ICON cycles are usually complete about 2.5-4 h after the nominal
time. Retry, or wait for the next cycle.

**ICON is selected but no coloured field appears.**
Check that the parameter selected in the left panel actually exists in the downloaded
set. ICON provides only the parameters requested in the download dialog; a field such as
CAPE absent from the request leaves the panel entry inactive. If the whole map is black,
the saved projection is corrupt; current builds sanitise an out-of-range centre
latitude on startup.
