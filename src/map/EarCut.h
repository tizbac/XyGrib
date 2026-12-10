#ifndef EARCUT_H
#define EARCUT_H

#include <cstdint>
#include <vector>

// Ear-clipping tessellation of a single simple ring (GSHHS coastlines are
// clean, non-self-intersecting rings; holes are modelled as separate
// sea-coloured polygons, so no hole handling is needed here).
namespace EarCut
{
    // ring: interleaved x,y coordinates. Returns triangle indices into ring.
    std::vector<uint32_t> clip (const std::vector<double>& ring);
}

#endif // EARCUT_H
