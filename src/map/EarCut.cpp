#include "EarCut.h"

namespace EarCut
{

//-------------------------------------------------------------------------------
static bool pointInTriangle (const std::vector<double>& r, int v,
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

//-------------------------------------------------------------------------------
std::vector<uint32_t> clip (const std::vector<double>& ring)
{
    std::vector<uint32_t> tris;
    const int n = static_cast<int> (ring.size () / 2);
    if (n < 3)
        return tris;

    std::vector<int> idx (static_cast<size_t> (n));
    for (int i = 0; i < n; i++)
        idx[static_cast<size_t> (i)] = i;

    // Ring orientation: ear tests depend on it.
    double area = 0;
    for (int i = 0; i < n; i++) {
        const int j = (i + 1) % n;
        area += ring[2 * static_cast<size_t> (i)] * ring[2 * static_cast<size_t> (j) + 1]
              - ring[2 * static_cast<size_t> (j)] * ring[2 * static_cast<size_t> (i) + 1];
    }
    const bool ccw = area > 0;

    int guard = n * n + 16;
    while (idx.size () > 3 && guard-- > 0) {
        bool clipped = false;
        const int m = static_cast<int> (idx.size ());
        for (int i = 0; i < m && !clipped; i++) {
            const int prev = idx[static_cast<size_t> ((i + m - 1) % m)];
            const int cur  = idx[static_cast<size_t> (i)];
            const int next = idx[static_cast<size_t> ((i + 1) % m)];
            const double ax = ring[2 * static_cast<size_t> (prev)];
            const double ay = ring[2 * static_cast<size_t> (prev) + 1];
            const double bx = ring[2 * static_cast<size_t> (cur)];
            const double by = ring[2 * static_cast<size_t> (cur) + 1];
            const double cx = ring[2 * static_cast<size_t> (next)];
            const double cy = ring[2 * static_cast<size_t> (next) + 1];
            const double cross = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            if (ccw ? cross <= 0 : cross >= 0)
                continue;   // reflex vertex
            bool inside = false;
            for (int j = 0; j < m; j++) {
                const int v = idx[static_cast<size_t> (j)];
                if (v == prev || v == cur || v == next)
                    continue;
                if (pointInTriangle (ring, v, prev, cur, next)) {
                    inside = true;
                    break;
                }
            }
            if (inside)
                continue;
            tris.push_back (static_cast<uint32_t> (prev));
            tris.push_back (static_cast<uint32_t> (cur));
            tris.push_back (static_cast<uint32_t> (next));
            idx.erase (idx.begin () + i);
            clipped = true;
        }
        if (!clipped)
            break;   // degenerate ring: give up rather than spin
    }
    if (idx.size () == 3) {
        tris.push_back (idx[0]);
        tris.push_back (idx[1]);
        tris.push_back (idx[2]);
    }
    return tris;
}

} // namespace EarCut
