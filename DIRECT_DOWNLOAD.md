# Building XyGrib with direct GRIB download

XyGrib normally fetched GRIB data through the OpenGribs broker
(`grbsrv.opengribs.org`). That broker lost its dataset backend in September 2026 and
downloads through it have not worked since. This branch adds a second path that fetches
straight from upstream providers, so no broker is involved, and makes that path the
default for the models it can serve.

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

## Which download path runs

| Setting | Path taken |
|---|---|
| unset | direct for GFS / NAM / WW3 / GWAM / ICON / ICON-EU; broker for other models |
| `XYGRIB_LOCAL_DOWNLOAD=1` (or `true` / `yes`) | same as unset; direct is already the default |
| `XYGRIB_LOCAL_DOWNLOAD=0` (or `false` / `no` / `off`) | broker only, as in older builds |
| `downloadLocal=false` in the settings file | broker only, unless the environment variable overrides it |

The environment variable is read on each download, so a wrapper script can select per
run. Settings live in `~/.config/xygrib.ini`.

Models the direct path cannot serve (ECMWF, Arpege, Arpege-EU, Arome, EWAM) fall back
to the legacy broker rather than failing outright.

## Models

| Model | Direct download | Notes |
|---|---|---|
| GFS 0.25 / 0.50 / 1.0 | yes | NOAA NOMADS GRIB filter |
| NAM CONUS / CACBN / Pacific | yes | NOAA NOMADS |
| WW3, GWAM | yes | wave fields, same host |
| ICON (global) | yes | DWD open data, hourly; +180 h on 00/12Z runs, +120 h on 06/18Z runs |
| ICON-EU | yes | DWD open data, hourly to +120 h |
| ICON-D2 | reader support | not offered in the download dialog |
| ECMWF | no | falls back to the broker |
| Arpege, Arpege-EU, Arome | no | falls back to the broker |
| EWAM | no | falls back to the broker |

The requested forecast horizon is not artificially capped. ICON steps beyond a
run's published range simply return 404 and are skipped, so the rest of the
download still completes.

## Why this works without a broker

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
