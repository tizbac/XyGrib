#ifndef MAPGLCANVAS_H
#define MAPGLCANVAS_H

#include <QColor>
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

        // The raster layers of one scene. meteo and fore share a size: the
        // widget plus marginPx on every side (the margin is real map area
        // around the viewport, so pans are done on the GPU without
        // re-rendering). base is optional: an opaque background image (the
        // RANGS reader); without one the canvas clears to the sea colour and
        // the GSHHS land comes from the coast-fill geometry.
        struct Scene {
            QImage base, meteo, fore;
            int    margin = 0;
            int    w = 0, h = 0;      // layer size (when no raster defines it)
            // A redraw that only changed one layer skips uploading the
            // others: they are the bulk of the per-redraw PCIe traffic.
            bool   uploadBase = true;
            bool   uploadMeteo = true;
            bool   uploadFore = true;
        };
        // Clears the pan shift.
        void setScene (const Scene& scene);

        // Group several uploads into one context bind: each setter normally
        // makes the QOpenGLWidget context current and releases it again,
        // which is expensive on some compositors (several milliseconds per
        // call for a few bytes of vertex data). Between beginUpload() and
        // endUpload() the setters assume the caller already holds it.
        void beginUpload ();
        void endUpload ();

        // Pan offset in pixels applied at sample time (widget pixel (x,y)
        // reads layer pixel (x+dx, y+dy)). Only the textures move: geometry
        // is placed by setGeomView().
        void setShift (double dxPx, double dyPx);

        // View transform for all geometry (coast fill, strokes, grid,
        // isolines), which arrives in projection units (Projection::projUnits):
        //     screen = (W/2 + sx*(u-cx), H/2 - sy*(v-cy))
        // Pan and zoom only change these four numbers.
        void setGeomView (double sx, double sy, double cx, double cy);

        // Background colour, used where no base image is set (GSHHS path).
        void setSeaColor (const QColor& c);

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

        // Coast fill as flat geometry: interleaved u, v, r, g, b, a per
        // vertex (projection units). Empty clears the layer.
        void setCoastFill (const std::vector<float>& verts);

        // Stroke segments (coast outlines, borders, rivers), same layout as
        // the isolines. Empty clears the layer.
        void setStrokes (const std::vector<LineInstance>& segs);

        // Lon/lat grid: same layout as the strokes, but it is rebuilt per
        // view, so it lives in its own buffer and only re-uploads when the
        // view (not the geometry) changed.
        void setGrid (const std::vector<LineInstance>& segs);

        // Meteo vectors (wind/wave/current arrows) as instanced segments,
        // and the covered-zone fill as triangles. Re-emitted per view change,
        // never per pan.
        void setMeteoVectors (const std::vector<LineInstance>& segs);
        void setMeteoFill (const std::vector<float>& verts);

        // Map labels as textured quads. The atlas holds every rasterized
        // string white-on-transparent; it is uploaded only when it changed
        // (new labels), the instances only when the view changed.
        void setLabels (const std::vector<LabelInstance>& labels);
        void setLabelAtlas (const QImage& atlas);

    protected:
        void initializeGL () override;
        void paintGL () override;
        void resizeGL (int w, int h) override;

    private:
        void uploadLayer (unsigned int& tex, const QImage& img, bool realloc);
        void uploadSegments (QOpenGLBuffer& vbo, int& count,
                             const std::vector<LineInstance>& segs);
        void applyGeomView (QOpenGLShaderProgram *prog, int viewport,
                            int centre, int scale);
        void drawSegments (QOpenGLBuffer& vbo, int count);
        void drawCoastFill ();
        void drawFillGeometry (QOpenGLBuffer& vbo, int count);
        void drawMeteoFill ();
        void drawLabels ();
        void cacheUniforms ();
        QOpenGLShaderProgram *createShaderProgram (const char *vert, const char *frag);

        // Uniform locations, resolved once after linking: glGetUniformLocation
        // is a driver-side name lookup (a synchronisation point on some
        // stacks) and the frame path asks for ~20 of them per paint.
        struct Uniforms {
            int tex = -1, uvScale = -1, uvBias = -1;            // layer program
            int coastViewport = -1, coastCentre = -1, coastScale = -1;
            int lineViewport = -1, lineCentre = -1, lineScale = -1;
            int labelViewport = -1, labelCentre = -1, labelScale = -1,
                labelAtlas = -1;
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
        QOpenGLBuffer         m_gridVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_gridCount = 0;
        QOpenGLBuffer         m_metVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_metCount = 0;
        QOpenGLBuffer         m_metFillVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_metFillCount = 0;
        QOpenGLShaderProgram *m_labelProg = nullptr;
        QOpenGLBuffer         m_labelCornerVbo { QOpenGLBuffer::VertexBuffer };
        QOpenGLBuffer         m_labelVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_labelCount = 0;
        unsigned int         m_texAtlas = 0;
        bool                 m_hasAtlas = false;
        QSize                m_atlasSize;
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
        unsigned int m_texBase   = 0;
        unsigned int m_texMeteo = 0;
        unsigned int m_texFore  = 0;
        bool         m_hasBase = false;  // false: clear to the sea colour
        bool         m_hasMeteo = false; // false: no meteo raster texture
        bool         m_hasFore = false;  // false: no place-name raster
        // Whether the matching layer texture actually has storage. A scene
        // without a meteo layer still updates m_layerW/H, so the next scene
        // of the same size used to take the glTexSubImage2D path on a
        // never-allocated texture (the black temperature map).
        int          m_texBaseW = 0, m_texBaseH = 0;
        int          m_texMeteoW = 0, m_texMeteoH = 0;
        int          m_texForeW = 0, m_texForeH = 0;
        QColor       m_sea = Qt::darkCyan;
        // View transform of the geometry (Projection::projUnits).
        double       m_sx = 1.0, m_sy = 1.0;
        double       m_cx = 0.0, m_cy = 0.0;
        int          m_layerW = 0;
        int          m_layerH = 0;
        int          m_margin = 0;      // layer extends this far past widget
        double       m_shiftX = 0.0;   // pixels
        double       m_shiftY = 0.0;
        bool         m_hasScene = false;
        bool         m_sceneRequested = false;
        bool         m_painted = false;
        bool         m_glBroken = false;
        bool         m_uploadBatch = false;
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