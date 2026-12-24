#include "EarCut.h"

#include <algorithm>
#include <cmath>

namespace EarCut
{

//-------------------------------------------------------------------------------
// Ear clipping with a linked list and a uniform vertex grid.
//
// GSHHS rings can be tens of thousands of points (a continent at the finest
// shipped level), and the test "is any other vertex inside this candidate
// triangle" is what makes ear clipping superlinear. Scanning the whole ring
// for every candidate cost seconds and froze the UI while zooming; a uniform
// grid over the ring's bounding box lets the test look only at the cells the
// triangle touches.
//-------------------------------------------------------------------------------
namespace
{

struct Grid
{
    double x0 = 0, y0 = 0, cw = 1, ch = 1;
    int    nx = 1, ny = 1;
    std::vector<std::vector<int>> cells;

    void build (const std::vector<double>& ring, int n)
    {
        double xmin = ring[0], xmax = ring[0];
        double ymin = ring[1], ymax = ring[1];
        for (int i = 1; i < n; i++) {
            const double x = ring[2 * i], y = ring[2 * i + 1];
            xmin = std::min (xmin, x);
            xmax = std::max (xmax, x);
            ymin = std::min (ymin, y);
            ymax = std::max (ymax, y);
        }
        nx = std::max (1, std::min (128, int (std::sqrt (double (n)))));
        ny = nx;
        x0 = xmin;
        y0 = ymin;
        cw = (xmax - xmin) / nx;
        ch = (ymax - ymin) / ny;
        if (cw <= 0) cw = 1;
        if (ch <= 0) ch = 1;
        cells.assign (size_t (nx) * size_t (ny), {});
        for (int i = 0; i < n; i++)
            cells[cellOf (ring[2 * i], ring[2 * i + 1])].push_back (i);
    }

    int cellX (double x) const
    {
        int cx = int ((x - x0) / cw);
        return std::max (0, std::min (nx - 1, cx));
    }
    int cellY (double y) const
    {
        int cy = int ((y - y0) / ch);
        return std::max (0, std::min (ny - 1, cy));
    }
    size_t cellOf (double x, double y) const
    {
        return size_t (cellY (y)) * size_t (nx) + size_t (cellX (x));
    }
};

bool pointInTriangle (const std::vector<double>& r, int v,
                      int a, int b, int c)
{
    const double ax = r[2 * a], ay = r[2 * a + 1];
    const double bx = r[2 * b], by = r[2 * b + 1];
    const double cx = r[2 * c], cy = r[2 * c + 1];
    const double px = r[2 * v], py = r[2 * v + 1];
    const double d1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    const double d2 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
    const double d3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
    const bool hasNeg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    const bool hasPos = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(hasNeg && hasPos);
}

} // namespace

//-------------------------------------------------------------------------------
std::vector<uint32_t> clip (const std::vector<double>& input)
{
    std::vector<uint32_t> tris;
    const int inputN = static_cast<int> (input.size () / 2);
    if (inputN < 3)
        return tris;

    // Drop consecutive duplicate points (and a repeated closing point) before
    // triangulating. Some GSHHS rings end with the same coordinate two or
    // three times (Antarctica does); a zero-length edge makes every adjacent
    // ear degenerate, and the duplicate vertex sits inside the ear triangles
    // so pointInTriangle() rejects them all, leaving the ring incompletely
    // filled. Triangles are mapped back to indices in the caller's ring.
    std::vector<double> ring;
    std::vector<uint32_t> srcIdx;
    ring.reserve (input.size ());
    srcIdx.reserve (static_cast<size_t> (inputN));
    for (int i = 0; i < inputN; i++) {
        const double x = input[2 * static_cast<size_t> (i)];
        const double y = input[2 * static_cast<size_t> (i) + 1];
        if (!ring.empty () && ring[ring.size () - 2] == x
            && ring[ring.size () - 1] == y)
            continue;
        ring.push_back (x);
        ring.push_back (y);
        srcIdx.push_back (static_cast<uint32_t> (i));
    }
    if (ring.size () >= 8
        && ring[0] == ring[ring.size () - 2]
        && ring[1] == ring[ring.size () - 1]) {
        ring.pop_back ();
        ring.pop_back ();
        srcIdx.pop_back ();
    }
    const int n = static_cast<int> (srcIdx.size ());
    if (n < 3)
        return tris;

    // Ring orientation: ear tests depend on it.
    double area = 0;
    for (int i = 0; i < n; i++) {
        const int j = (i + 1) % n;
        area += ring[2 * static_cast<size_t> (i)] * ring[2 * static_cast<size_t> (j) + 1]
              - ring[2 * static_cast<size_t> (j)] * ring[2 * static_cast<size_t> (i) + 1];
    }
    const bool ccw = area > 0;

    std::vector<int>  prevI, nextI;
    prevI.resize (size_t (n));
    nextI.resize (size_t (n));
    std::vector<char> removed (size_t (n), 0);
    for (int i = 0; i < n; i++) {
        prevI[size_t (i)] = (i + n - 1) % n;
        nextI[size_t (i)] = (i + 1) % n;
    }

    Grid grid;
    grid.build (ring, n);

    auto isEar = [&] (int cur) {
        const int a = prevI[size_t (cur)];
        const int b = cur;
        const int c = nextI[size_t (cur)];
        const double ax = ring[2 * a], ay = ring[2 * a + 1];
        const double bx = ring[2 * b], by = ring[2 * b + 1];
        const double cx = ring[2 * c], cy = ring[2 * c + 1];
        const double cross = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (ccw ? cross <= 0 : cross >= 0)
            return false;               // reflex vertex
        // Candidate vertices: the grid cells covered by the triangle's bbox.
        const double xmin = std::min (ax, std::min (bx, cx));
        const double xmax = std::max (ax, std::max (bx, cx));
        const double ymin = std::min (ay, std::min (by, cy));
        const double ymax = std::max (ay, std::max (by, cy));
        const int cx0 = grid.cellX (xmin), cx1 = grid.cellX (xmax);
        const int cy0 = grid.cellY (ymin), cy1 = grid.cellY (ymax);
        for (int gy = cy0; gy <= cy1; gy++) {
            for (int gx = cx0; gx <= cx1; gx++) {
                for (int v : grid.cells[size_t (gy) * size_t (grid.nx) + size_t (gx)]) {
                    if (removed[size_t (v)] || v == a || v == b || v == c)
                        continue;
                    const double vx = ring[2 * v], vy = ring[2 * v + 1];
                    if (vx < xmin || vx > xmax || vy < ymin || vy > ymax)
                        continue;
                    if (pointInTriangle (ring, v, a, b, c))
                        return false;
                }
            }
        }
        return true;
    };

    int cur = 0;
    int remaining = n;
    int fails = 0;
    while (remaining > 3) {
        if (isEar (cur)) {
            tris.push_back (srcIdx[size_t (prevI[size_t (cur)])]);
            tris.push_back (srcIdx[size_t (cur)]);
            tris.push_back (srcIdx[size_t (nextI[size_t (cur)])]);
            const int p = prevI[size_t (cur)];
            const int q = nextI[size_t (cur)];
            nextI[size_t (p)] = q;
            prevI[size_t (q)] = p;
            removed[size_t (cur)] = 1;
            remaining--;
            cur = q;
            fails = 0;
        }
        else {
            cur = nextI[size_t (cur)];
            if (++fails > remaining)
                break;      // no ear left (self-intersecting/degenerate ring)
        }
    }
    if (remaining == 3) {
        int a = -1, b = -1, c = -1;
        for (int i = 0; i < n && a < 0; i++) {
            if (! removed[size_t (i)])
                a = i;
        }
        if (a >= 0) {
            b = nextI[size_t (a)];
            c = nextI[size_t (b)];
            if (! removed[size_t (b)] && ! removed[size_t (c)]) {
                tris.push_back (srcIdx[size_t (a)]);
                tris.push_back (srcIdx[size_t (b)]);
                tris.push_back (srcIdx[size_t (c)]);
            }
        }
    }
    return tris;
}

} // namespace EarCut
