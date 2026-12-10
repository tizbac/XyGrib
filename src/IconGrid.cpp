/**********************************************************************
XyGrib: meteorological GRIB file viewer
Copyright (C) 2008-2012 - Jacques Zaninetti - http://www.zygrib.org

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
***********************************************************************/

#include "IconGrid.h"
#include "DataDefines.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace {

const double DEG2RAD = M_PI / 180.0;

inline void toUnitVector (double lat, double lon,
                          double& x, double& y, double& z)
{
    const double la = lat * DEG2RAD;
    const double lo = lon * DEG2RAD;
    const double cl = std::cos (la);
    x = cl * std::cos (lo);
    y = cl * std::sin (lo);
    z = std::sin (la);
}

// Nice target spacings, largest first. The resampled grid is only for display
// and point queries, so picking the smallest nice spacing that still resolves
// the source density keeps files (and lookups) small.
const double kNiceSpacing[] = {
    1.0, 0.5, 0.25, 0.125, 0.0625, 0.05, 0.03125, 0.025, 0.02, 0.01
};

} // namespace

//---------------------------------------------------------------------------
IconGrid::IconGrid ()
{
}

void IconGrid::KdTree::clear ()
{
    px.clear (); py.clear (); pz.clear ();
    order.clear (); left.clear (); right.clear (); axis.clear ();
    root = -1;
}

void IconGrid::setLatitudes (const std::vector<float>& lat)
{
    if (lat.size () != srcLat.size ()) {
        // A new domain: discard any previously built target.
        targetBuilt = false;
        mapIndex.clear ();
        tree.clear ();
        ni = nj = 0;
    }
    srcLat = lat;
    srcN = (int)srcLat.size ();
}

void IconGrid::setLongitudes (const std::vector<float>& lon)
{
    if (lon.size () != srcLon.size ()) {
        targetBuilt = false;
        mapIndex.clear ();
        tree.clear ();
        ni = nj = 0;
    }
    srcLon = lon;
    srcN = (int)srcLon.size ();
}

bool IconGrid::hasCoordinates () const
{
    return srcN > 0 && srcLat.size () == srcLon.size ();
}

bool IconGrid::isReady () const
{
    return targetBuilt && ni >= 2 && nj >= 2
        && mapIndex.size () == (size_t)ni * (size_t)nj;
}

double IconGrid::chooseSpacing () const
{
    double laMin = 90.0, laMax = -90.0;
    double loMin = 180.0, loMax = -180.0;
    for (int i = 0; i < srcN; i++) {
        const double la = srcLat[i];
        const double lo = srcLon[i];
        if (! std::isfinite (la) || ! std::isfinite (lo))
            continue;
        laMin = std::min (laMin, la);
        laMax = std::max (laMax, la);
        loMin = std::min (loMin, lo);
        loMax = std::max (loMax, lo);
    }

    const double latSpan = std::max (0.001, laMax - laMin);
    double lonSpan = std::max (0.001, loMax - loMin);
    if (lonSpan > 300.0)
        lonSpan = 360.0;

    const double midLat = 0.5 * (laMin + laMax) * DEG2RAD;
    const double area = latSpan * lonSpan * std::max (0.05, std::cos (midLat));
    const double density = std::sqrt (area / std::max (1, srcN));

    for (size_t i = 0; i < sizeof (kNiceSpacing) / sizeof (kNiceSpacing[0]); i++) {
        if (kNiceSpacing[i] >= density)
            return kNiceSpacing[i];
    }
    return kNiceSpacing[sizeof (kNiceSpacing) / sizeof (kNiceSpacing[0]) - 1];
}

void IconGrid::buildTree ()
{
    tree.clear ();
    if (srcN <= 0)
        return;

    tree.px.resize (srcN);
    tree.py.resize (srcN);
    tree.pz.resize (srcN);
    for (int i = 0; i < srcN; i++) {
        double x, y, z;
        toUnitVector (srcLat[i], srcLon[i], x, y, z);
        tree.px[i] = (float)x;
        tree.py[i] = (float)y;
        tree.pz[i] = (float)z;
    }

    tree.order.resize (srcN);
    std::iota (tree.order.begin (), tree.order.end (), 0);
    tree.left.assign (srcN, -1);
    tree.right.assign (srcN, -1);
    tree.axis.assign (srcN, 0);
    tree.root = buildTreeRec (0, srcN, 0);
}

int IconGrid::buildTreeRec (int lo, int hi, int depth)
{
    if (lo >= hi)
        return -1;

    const int axisIdx = depth % 3;
    const int mid = lo + (hi - lo) / 2;

    std::vector<int>& ord = tree.order;
    const std::vector<float>& arr =
            axisIdx == 0 ? tree.px : (axisIdx == 1 ? tree.py : tree.pz);

    std::nth_element (ord.begin () + lo, ord.begin () + mid, ord.begin () + hi,
                      [&arr] (int a, int b) { return arr[a] < arr[b]; });

    tree.axis[mid]   = (unsigned char)axisIdx;
    tree.left[mid]   = buildTreeRec (lo, mid, depth + 1);
    tree.right[mid]  = buildTreeRec (mid + 1, hi, depth + 1);
    return mid;
}

void IconGrid::nearestRec (int node, double tx, double ty, double tz,
                           const g2int *valid,
                           int& bestIdx, double& bestDist) const
{
    if (node < 0)
        return;

    const int p = tree.order[node];
    const double dx = (double)tree.px[p] - tx;
    const double dy = (double)tree.py[p] - ty;
    const double dz = (double)tree.pz[p] - tz;
    const double d2 = dx * dx + dy * dy + dz * dz;

    if ((! valid || valid[p]) && d2 < bestDist) {
        bestDist = d2;
        bestIdx  = p;
    }

    const int axisIdx = tree.axis[node];
    const double coord =
            axisIdx == 0 ? tree.px[p] : (axisIdx == 1 ? tree.py[p] : tree.pz[p]);
    const double target = axisIdx == 0 ? tx : (axisIdx == 1 ? ty : tz);
    const double diff = target - coord;

    const int nearChild = diff < 0 ? tree.left[node] : tree.right[node];
    const int farChild  = diff < 0 ? tree.right[node] : tree.left[node];

    nearestRec (nearChild, tx, ty, tz, valid, bestIdx, bestDist);
    if (diff * diff < bestDist)
        nearestRec (farChild, tx, ty, tz, valid, bestIdx, bestDist);
}

int IconGrid::nearest (double lat, double lon, const g2int *valid) const
{
    if (tree.empty ())
        return -1;

    double tx, ty, tz;
    toUnitVector (lat, lon, tx, ty, tz);

    int bestIdx = -1;
    double bestDist = std::numeric_limits<double>::max ();
    nearestRec (tree.root, tx, ty, tz, valid, bestIdx, bestDist);
    return bestIdx;
}

bool IconGrid::buildTarget (double preferredSpacing)
{
    if (! hasCoordinates ())
        return false;
    if (targetBuilt)
        return true;

    double laMin = 90.0, laMax = -90.0;
    double loMin = 180.0, loMax = -180.0;
    for (int i = 0; i < srcN; i++) {
        const double la = srcLat[i];
        const double lo = srcLon[i];
        if (! std::isfinite (la) || ! std::isfinite (lo))
            continue;
        laMin = std::min (laMin, la);
        laMax = std::max (laMax, la);
        loMin = std::min (loMin, lo);
        loMax = std::max (loMax, lo);
    }
    if (laMin > laMax || loMin > loMax)
        return false;

    double spacing = (preferredSpacing > 0.0) ? preferredSpacing : chooseSpacing ();
    if (! (spacing > 0.0))
        return false;

    const bool globalLon = (loMax - loMin) > 300.0;

    if (globalLon) {
        // Cover the full circle with cell-centre coordinates, duplicating
        // neither seam.  Keep xmin strictly greater than -180: Grib2Record
        // shifts any grid whose xmin <= -180 by +360, which would move half
        // the globe off-screen and centre the map on the Pacific.
        ni = (int)std::llround (360.0 / spacing);
        if (ni < 2) ni = 2;
        di = 360.0 / ni;
        xmin = -180.0 + 0.5 * di;
        xmax = xmin + (ni - 1) * di;

        ymin = -90.0;
        ymax = 90.0;
        nj = (int)std::llround (180.0 / spacing) + 1;
        if (nj < 2) nj = 2;
        dj = (ymax - ymin) / (nj - 1);
    }
    else {
        xmin = std::floor (loMin / spacing) * spacing;
        xmax = std::ceil  (loMax / spacing) * spacing;
        ni = (int)std::llround ((xmax - xmin) / spacing) + 1;
        if (ni < 2) ni = 2;
        di = (xmax - xmin) / (ni - 1);

        ymin = std::floor (laMin / spacing) * spacing;
        ymax = std::ceil  (laMax / spacing) * spacing;
        nj = (int)std::llround ((ymax - ymin) / spacing) + 1;
        if (nj < 2) nj = 2;
        dj = (ymax - ymin) / (nj - 1);
    }

    targetSpacing = spacing;
    buildTree ();

    mapIndex.assign ((size_t)ni * (size_t)nj, -1);
    for (int j = 0; j < nj; j++) {
        const double lat = ymin + j * dj;
        for (int i = 0; i < ni; i++) {
            const double lon = xmin + i * di;
            mapIndex[(size_t)j * ni + i] = nearest (lat, lon, nullptr);
        }
    }

    targetBuilt = true;
    return true;
}

void IconGrid::resample (const g2float *values, const g2int *valid, int srcCount,
                         std::vector<g2float>& out) const
{
    const size_t n = (size_t)ni * (size_t)nj;
    out.assign (n, GRIB_NOTDEF);
    if (! values || ! isReady () || srcCount < srcN)
        return;

    for (int j = 0; j < nj; j++) {
        const double lat = ymin + j * dj;
        for (int i = 0; i < ni; i++) {
            const size_t t = (size_t)j * ni + i;
            int idx = mapIndex[t];
            if (idx < 0 || idx >= srcN) {
                out[t] = GRIB_NOTDEF;
                continue;
            }
            if (valid && ! valid[idx]) {
                // The nearest cell has no data for this field; look for the
                // nearest one that does. This is rare for ICON global/EU but
                // happens with the D2 land/sea mask.
                const double lon = xmin + i * di;
                idx = nearest (lat, lon, valid);
                if (idx < 0) {
                    out[t] = GRIB_NOTDEF;
                    continue;
                }
            }
            out[t] = values[idx];
        }
    }
}
