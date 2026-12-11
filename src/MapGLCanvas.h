#ifndef MAPGLCANVAS_H
#define MAPGLCANVAS_H

#include <QOpenGLWidget>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QOpenGLVertexArrayObject>
#include <QSurfaceFormat>
#include <QImage>
#include <QPainter>
#include <functional>
#include <vector>

#include "LineGeometry.h"

/**
 * Surface format the map canvas shaders require (#version 330 core).
 *
 * Qt's default is a 2.x compatibility request. Mesa answers that with a
 * 4.x compatibility context (GLSL 330 happens to work), but the NVIDIA
 * blob honors it literally (2.1), where every shader fails to compile and
 * the widget stays black. Request the version explicitly instead.
 *
 * This format is also installed as the application default (see main.cpp),
 * because the widget context and the context Qt composites the window with
 * must use the same API: on Wayland a desktop-GL widget inside a GLES
 * composited window is never shown (black map).
 */
QSurfaceFormat mapGLCanvasFormat ();

/**
 * True when a context with mapGLCanvasFormat() can be created and reports
 * desktop OpenGL >= 3.3 (logs the version it got otherwise). A Qt setup that
 * cannot provide it must stay on the raster map.
 */
bool mapGLContextAvailable ();

/**
 * GPU canvas for the map: composites cached scene layers with a shader
 * program instead of re-rasterizing the whole scene per paint.
 *
 * The layers (base map, meteo/vector overlay) are rendered offscreen by
 * the existing QPainter code (MapDrawer) and handed over with setScene().
 * Panning within the margin window is a pure GPU operation: the same
 * textures are re-sampled with a shifted UV (cylindrical projections make
 * a pan an exact screen translation); anything else re-renders the layers.
 *
 * The widget is inert: all interaction stays with the parent (Terrain), so
 * mouse events are transparent and child widgets (POIs) stack above.
 */
// A scalar GRIB field ready for the fragment-shader colormap: the grid
// values (NaN where undefined), the grid geometry, the value range, a 256
// entry colormap LUT and a half-resolution per-pixel lon/lat mapping.
struct FieldLayer
{
    std::vector<float> values;              // ni * nj, NaN = undefined
    int ni = 0, nj = 0;
    double lon0 = 0, lat0 = 0;
    double dlon = 0, dlat = 0;
    double vmin = 0, vmax = 0;
    std::vector<float> lut;                // 256 * 4 floats (rgba 0..1)
    // Per-pixel lon/lat mapping of the layer, at half resolution. On a
    // cylindrical projection the longitude depends only on the column and
    // the latitude only on the row, so it is stored as two 1-D tables
    // (separable) - filling the 2-D version costs ~750k inverse projections
    // per redraw, the two tables ~1.8k.
    bool separable = false;
    std::vector<float> mapX;              // mapW longitudes
    std::vector<float> mapY;              // mapH latitudes
    std::vector<float> map;               // mapW * mapH * 2 (lon, lat)
    int mapW = 0, mapH = 0;
    bool empty () const {return values.empty ();}
};


class MapGLCanvas : public QOpenGLWidget, protected QOpenGLExtraFunctions
{
    public:
        explicit MapGLCanvas (QWidget *parent = nullptr);

        // Upload the layer images (ARGB32, converted to premultiplied here).
        // All must have the same size: the widget plus marginPx on every
        // side (the margin is real map area around the viewport, so pans
        // can be done on the GPU without re-rendering). Clears the shift.
        // uploadBase/uploadFore let a redraw that only changed the meteo
        // layer (forecast step, parameter) skip the other two: they are the
        // bulk of the per-redraw PCIe traffic.
        void setScene (const QImage& base, const QImage& meteo,
                       const QImage& fore, int marginPx,
                       bool uploadBase = true, bool uploadFore = true);

        // Pan offset in pixels applied at sample time (widget pixel (x,y)
        // reads layer pixel (x+dx, y+dy)).
        void setShift (double dxPx, double dyPx);

        // Invoked once the GL context/shaders are ready, so the owner can
        // re-render layers that were refused before initialization.
        std::function<void()> onReady;

        // True once a scene has been uploaded and the context is alive.
        bool hasScene () const { return m_hasScene; }

        // True once the owner asked for a scene, even if the upload was
        // refused (no context yet / shaders failed). The Terrain watchdog
        // uses it to tell "nothing to show yet" from "GL is not working".
        bool sceneRequested () const { return m_sceneRequested; }

        // True once paintGL actually ran - the watchdog in Terrain uses this
        // to fall back to the raster path when the GL canvas never paints.
        bool hasPainted () const { return m_painted; }

        // Isolines as GL line geometry: one LineInstance per segment. Empty
        // clears the layer.
        void setIsolines (const std::vector<LineInstance>& segs);

        // Scalar-field colormap layer (empty clears it).
        void setField (const FieldLayer& field);

        // Coast fill as flat geometry: interleaved x, y, r, g, b, a per
        // vertex (screen pixels). Empty clears the layer.
        void setCoastFill (const std::vector<float>& verts);

        // Stroke segments (coast outlines, borders, rivers), same layout as
        // the isolines. Empty clears the layer.
        void setStrokes (const std::vector<LineInstance>& segs);

    protected:
        void initializeGL () override;
        void paintGL () override;
        void resizeGL (int w, int h) override;

    private:
        void uploadLayer (unsigned int& tex, const QImage& img, bool realloc);
        void uploadSegments (QOpenGLBuffer& vbo, int& count,
                             const std::vector<LineInstance>& segs);
        void drawSegments (QOpenGLBuffer& vbo, int count,
                           double biasX, double biasY);
        void cacheUniforms ();
        QOpenGLShaderProgram *createShaderProgram (const char *vert, const char *frag);

        // Uniform locations, resolved once after linking: glGetUniformLocation
        // is a driver-side name lookup (a synchronisation point on some
        // stacks) and the frame path asks for ~20 of them per paint.
        struct Uniforms {
            int tex = -1, uvScale = -1, uvBias = -1;            // layer program
            int coastViewport = -1, coastOffset = -1;           // coast fill
            int lineViewport = -1, lineHalfWidth = -1, lineOffset = -1;
            int fieldUvScale = -1, fieldUvBias = -1, fieldGridSize = -1,
                fieldGeo = -1, fieldVRange = -1, fieldGrid = -1,
                fieldMap = -1, fieldMapX = -1, fieldMapY = -1,
                fieldSeparable = -1, fieldLut = -1;
        } m_u;

        QOpenGLShaderProgram *m_progOwn = nullptr;
        QOpenGLBuffer         m_vbo     { QOpenGLBuffer::VertexBuffer };
        QOpenGLVertexArrayObject m_vao;    // core profile requires a bound VAO
        QOpenGLShaderProgram *m_lineProg = nullptr;
        QOpenGLBuffer         m_lineCornerVbo { QOpenGLBuffer::VertexBuffer };
        QOpenGLBuffer         m_lineVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_isolCount = 0;
        QOpenGLBuffer         m_strokeVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_strokeCount = 0;
        QOpenGLShaderProgram *m_fieldProg = nullptr;
        QOpenGLBuffer         m_fieldVbo  { QOpenGLBuffer::VertexBuffer };
        unsigned int m_texGrid = 0, m_texMap = 0, m_texLut = 0;
        unsigned int m_texMapX = 0, m_texMapY = 0;
        int          m_fieldNi = 0, m_fieldNj = 0;
        // Allocation size of the 2-D lon/lat mapping texture. The separable
        // path allocates m_texMapX/m_texMapY instead, so this size - not the
        // field's mapW/mapH - decides whether m_texMap has storage.
        int          m_mapTexW = 0, m_mapTexH = 0;
        bool         m_hasField = false;
        bool         m_fieldSeparable = false;
        QOpenGLShaderProgram *m_coastProg = nullptr;
        QOpenGLBuffer         m_coastVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_coastCount = 0;
        // Only the scalars needed by the shader uniforms (copying the whole
        // FieldLayer would duplicate the grid/lut/map vectors every render).
        double       m_fieldLon0 = 0, m_fieldLat0 = 0;
        double       m_fieldDlon = 0, m_fieldDlat = 0;
        double       m_fieldVmin = 0, m_fieldVmax = 0;
        float                m_halfWidth = 1.0f;   // isoline half width, px
        unsigned int m_texBase   = 0;
        unsigned int m_texMeteo = 0;
        unsigned int m_texFore  = 0;
        int          m_layerW = 0;
        int          m_layerH = 0;
        int          m_margin = 0;      // layer extends this far past widget
        double       m_shiftX = 0.0;   // pixels
        double       m_shiftY = 0.0;
        bool         m_hasScene = false;
        bool         m_sceneRequested = false;
        bool         m_painted = false;
        bool         m_glBroken = false;
};

/**
 * Transparent, mouse-pass-through child of Terrain that carries the zone
 * selection rectangle and the orthodrome line, so the GL canvas never has
 * to repaint for them. Terrain feeds drawFn (called with the overlay
 * painter and the overlay's size) and invalidates with update().
 */
class SelectOverlay : public QWidget
{
    public:
        explicit SelectOverlay (QWidget *parent = nullptr);

        std::function<void (QPainter&)> drawFn;

    protected:
        void paintEvent (QPaintEvent*) override;
};

#endif // MAPGLCANVAS_H