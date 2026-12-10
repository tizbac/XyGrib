#include "MapGLCanvas.h"

#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QMatrix4x4>

//-------------------------------------------------------------------------------
// Composite shader: one textured quad per layer. The fragment stage just
// fetches the layer texel; blending (premultiplied) stacks overlay over
// base. The pan shift is added to the UVs so a pan re-samples the cached
// textures on the GPU instead of re-rasterizing the scene.
//-------------------------------------------------------------------------------
static const char *kVertSrc =
    "#version 330 core\n"
    "in vec2 aPos;\n"
    "out vec2 vUv;\n"
    "uniform vec2 uShiftUv;\n"
    "void main() {\n"
    "    vec2 uv = vec2((aPos.x + 1.0) * 0.5, (1.0 - aPos.y) * 0.5);\n"
    "    vUv = uv + uShiftUv;\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "}\n";

static const char *kFragSrc =
    "#version 330 core\n"
    "in vec2 vUv;\n"
    "uniform sampler2D uTex;\n"
    "out vec4 oColor;\n"
    "void main() {\n"
    "    oColor = texture(uTex, vUv);\n"
    "}\n";

static const float kQuad[8] = { -1,-1,  1,-1,  -1,1,  1,1 };

//===============================================================================
MapGLCanvas::MapGLCanvas (QWidget *parent)
    : QOpenGLWidget (parent)
{
    // All interaction belongs to the parent (Terrain); POI children stack
    // above this canvas and must keep receiving their events.
    setAttribute (Qt::WA_TransparentForMouseEvents, true);
    setAutoFillBackground (false);
}

//-------------------------------------------------------------------------------
void MapGLCanvas::initializeGL ()
{
    initializeOpenGLFunctions ();

    m_prog = createShaderProgram (kVertSrc, kFragSrc);
    if (m_prog == 0) {
        m_glBroken = true;
        return;
    }
    qInfo () << "MapGLCanvas: GL init ok, prog" << m_prog
             << "version" << (const char*) glGetString (GL_VERSION)
             << "renderer" << (const char*) glGetString (GL_RENDERER);

    glGenTextures (1, &m_texBase);
    glGenTextures (1, &m_texOver);
    for (unsigned int *t : { &m_texBase, &m_texOver }) {
        glBindTexture (GL_TEXTURE_2D, *t);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    // Fullscreen quad (triangle strip), owned by the canvas.
    m_vbo.create ();
    m_vbo.bind ();
    m_vbo.setUsagePattern (QOpenGLBuffer::StaticDraw);
    m_vbo.allocate (kQuad, sizeof kQuad);
}

//-------------------------------------------------------------------------------
unsigned int MapGLCanvas::createShaderProgram (const char *vert, const char *frag)
{
    QOpenGLShaderProgram *prog = new QOpenGLShaderProgram (this);
    if (!prog->addShaderFromSourceCode (QOpenGLShader::Vertex, vert)
        || !prog->addShaderFromSourceCode (QOpenGLShader::Fragment, frag)
        || !prog->link ()) {
        qWarning () << "MapGLCanvas: shader link failed:" << prog->log ();
        delete prog;
        return 0;
    }
    m_progOwn = prog;
    return prog->programId ();
}

//-------------------------------------------------------------------------------
void MapGLCanvas::uploadLayer (unsigned int& tex, const QImage& img)
{
    const QImage prem = img.convertToFormat (QImage::Format_ARGB32_Premultiplied);
    glBindTexture (GL_TEXTURE_2D, tex);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8,
                  prem.width (), prem.height (), 0,
                  GL_BGRA, GL_UNSIGNED_BYTE, prem.constBits ());
}

//-------------------------------------------------------------------------------
void MapGLCanvas::setScene (const QImage& base, const QImage& overlay)
{
    if (m_glBroken || m_prog == 0)
        return;
    makeCurrent ();
    uploadLayer (m_texBase, base);
    uploadLayer (m_texOver, overlay);
    m_layerW = base.width ();
    m_layerH = base.height ();
    m_shiftX = m_shiftY = 0.0;
    m_hasScene = true;
    doneCurrent ();
}

//-------------------------------------------------------------------------------
void MapGLCanvas::setShift (double dxPx, double dyPx)
{
    m_shiftX = dxPx;
    m_shiftY = dyPx;
    update ();
}

//-------------------------------------------------------------------------------
void MapGLCanvas::resizeGL (int, int)
{
    // Viewport is set per paint; nothing to reallocate (textures are
    // layer-sized, not widget-sized).
}

//-------------------------------------------------------------------------------
void MapGLCanvas::paintGL ()
{
    if (m_glBroken || m_prog == 0 || m_layerW <= 0)
        return;

    glViewport (0, 0, width (), height ());
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);

    m_progOwn->bind ();
    m_progOwn->setUniformValue (m_progOwn->uniformLocation ("uTex"), 0);
    m_progOwn->setAttributeValue ("aPos", 0);
    m_vbo.bind ();
    glEnableVertexAttribArray (0);
    glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    const double su = m_layerW > 0 ? m_shiftX / m_layerW : 0.0;
    const double sv = m_layerH > 0 ? m_shiftY / m_layerH : 0.0;
    m_progOwn->setUniformValue (m_progOwn->uniformLocation ("uShiftUv"),
                                float (su), float (sv));

    // Base layer: opaque, no blending.
    glDisable (GL_BLEND);
    glBindTexture (GL_TEXTURE_2D, m_texBase);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);

    // Overlay layer: premultiplied alpha over the base.
    glEnable (GL_BLEND);
    glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture (GL_TEXTURE_2D, m_texOver);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);

    glDisableVertexAttribArray (0);
    m_painted = true;
}

//===============================================================================
SelectOverlay::SelectOverlay (QWidget *parent)
    : QWidget (parent)
{
    setAttribute (Qt::WA_TransparentForMouseEvents, true);
    setAttribute (Qt::WA_NoSystemBackground, true);
    setAttribute (Qt::WA_TranslucentBackground, true);
}

//-------------------------------------------------------------------------------
void SelectOverlay::paintEvent (QPaintEvent*)
{
    if (!drawFn)
        return;
    QPainter pnt (this);
    pnt.setRenderHint (QPainter::Antialiasing, true);
    drawFn (pnt);
}