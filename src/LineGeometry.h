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

#ifndef LINEGEOMETRY_H
#define LINEGEOMETRY_H

#include <cstdint>

// One line segment for the GL map line shader: the two endpoints in
// *projection units* (see Projection::projUnits - the view-independent
// coordinate space the vertex shader maps to the screen) plus the stroke
// colour as non-premultiplied bytes in r,g,b,a memory order (the shader
// multiplies by its antialiasing coverage and the canvas blends with
// GL_ONE/GL_ONE_MINUS_SRC_ALPHA) and the full stroke width in pixels.
//
// The canvas draws these instanced (a static four-corner quad per segment),
// so a segment costs 24 bytes instead of the 240 bytes of the old expanded
// six-vertex layout - which matters: a zoomed-out GSHHS view has well over
// 100k coast/border/river/grid segments.
//
// Shared by MapGLCanvas (shader input), Terrain (coast, borders, rivers,
// isolines, meteo arrows), LonLatGrid and GribPlot, so it lives in its own
// header instead of pulling the QOpenGLWidget API into every producer.
// The GL canvas covers the widget plus this many pixels on every side. Both
// the raster layers (meteo, place names) and the geometry buffer are built
// for that padded area, so a pan of up to kGLMargin pixels is a GPU-only
// operation (texture shift + geometry view uniforms).
constexpr double kGLMargin = 384.0;

// One map label (place name, city dot) as a textured quad. The anchor is in
// projection units, the rect is a screen-space offset + size from it, and uv
// picks the glyph bitmap out of the shared label atlas. Text is rasterized
// white-on-transparent, so the atlas alpha is the coverage and the colour
// comes from the instance.
struct LabelInstance
{
    float u = 0.0f, v = 0.0f;         // anchor, projection units
    float dx = 0.0f, dy = 0.0f;       // quad top-left offset from the anchor, px
    float w = 0.0f, h = 0.0f;         // quad size, px
    float u0 = 0.0f, v0 = 0.0f;       // atlas rect, normalized
    float u1 = 0.0f, v1 = 0.0f;
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

struct LineInstance
{
    float x0 = 0.0f, y0 = 0.0f;
    float x1 = 0.0f, y1 = 0.0f;
    uint8_t r = 0, g = 0, b = 0, a = 255;
    // Full stroke width in pixels. The shader expands the quad by w/2 on
    // each side, so a 2 px line (the map strokes' default) needs w = 2.
    float w = 2.0f;
};

#endif
