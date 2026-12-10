#ifndef MAPGLCANVAS_H
#define MAPGLCANVAS_H

#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QImage>
#include <QPainter>
#include <functional>
#include <vector>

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
class MapGLCanvas : public QOpenGLWidget, protected QOpenGLFunctions
{
    public:
        explicit MapGLCanvas (QWidget *parent = nullptr);

        // Upload the layer images (ARGB32, converted to premultiplied here).
        // Both must have the same size. Clears the shift.
        void setScene (const QImage& base, const QImage& overlay);

        // Pan offset in pixels applied at sample time (widget pixel (x,y)
        // reads layer pixel (x+dx, y+dy)).
        void setShift (double dxPx, double dyPx);

        // True once a scene has been uploaded and the context is alive.
        bool hasScene () const { return m_hasScene; }

        // True once paintGL actually ran - the watchdog in Terrain uses this
        // to fall back to the raster path when the GL canvas never paints.
        bool hasPainted () const { return m_painted; }

        // Isolines as GL line geometry: interleaved floats, 10 per vertex
        // (p0 xy, p1 xy, side, t, rgba), six vertices per segment. Empty
        // clears the layer.
        void setIsolines (const std::vector<float>& verts);

    protected:
        void initializeGL () override;
        void paintGL () override;
        void resizeGL (int w, int h) override;

    private:
        void uploadLayer (unsigned int& tex, const QImage& img);
        unsigned int createShaderProgram (const char *vert, const char *frag);

        QOpenGLShaderProgram *m_progOwn = nullptr;
        QOpenGLBuffer         m_vbo     { QOpenGLBuffer::VertexBuffer };
        QOpenGLShaderProgram *m_lineProg = nullptr;
        QOpenGLBuffer         m_lineVbo  { QOpenGLBuffer::VertexBuffer };
        int                  m_isolCount = 0;
        float                m_halfWidth = 1.0f;   // isoline half width, px
        unsigned int m_prog   = 0;
        unsigned int m_texBase   = 0;
        unsigned int m_texOver   = 0;
        int          m_layerW = 0;
        int          m_layerH = 0;
        double       m_shiftX = 0.0;   // pixels
        double       m_shiftY = 0.0;
        bool         m_hasScene = false;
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