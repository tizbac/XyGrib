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

#include <iostream>
#include <cassert>

#include <QApplication>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QMessageBox>

#include "Terrain.h"
#include "Orthodromie.h"
#include "Font.h"
#include "DataQString.h"
#include "IsoLine.h"
#include "map/EarCut.h"
#include "LonLatGrid.h"
#include "map/GshhsReader.h"
#include <QHash>
#include <QElapsedTimer>
#include <QDateTime>
#include <typeinfo>
#include "GriddedReader.h"
#include "GriddedRecord.h"
#include <limits>
#include "MapGLCanvas.h"
#include "LineGeometry.h"

// Opt-in profiling of the GL path: XYGRIB_GL_PROFILE=1 logs per-phase timings
// (layer rasterisation, geometry build, texture upload, frame paint).
static bool glProfile ()
{
    static const bool on = qEnvironmentVariableIsSet ("XYGRIB_GL_PROFILE");
    return on;
}

// Opt-in headless benchmark: XYGRIB_GL_BENCH=1 drives a fixed redraw/zoom
// sequence on the live map, so the timings above can be collected without a
// display (xvfb-run). XYGRIB_GL_HOLD=1 keeps the app alive on the cached-base
// state afterwards, for a screenshot.
static bool glBench ()
{
    static const bool on = qEnvironmentVariableIsSet ("XYGRIB_GL_BENCH");
    return on;
}

//---------------------------------------------------------
// Constructeur
//---------------------------------------------------------
Terrain::Terrain (QWidget *parent, Projection *proj, std::shared_ptr<GshhsReader> gshhsReader)
    : QWidget(parent)
{
    setSizePolicy (QSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding));
    this->proj = proj;
    
    quality = 0;
    selX0 = selY0 = 0;
    selX1 = selY1 = 0;
    lastMouseX = -1;
    lastMouseY = -1;
    setAutoFillBackground (false);
    drawCartouche = true;

    glMode = false;
    glCanvas = nullptr;
    selOverlay = nullptr;
    lastGLProj = nullptr;
    glShiftX = glShiftY = 0.0;
    
    timerResize = new QTimer(this);
    assert(timerResize);
    timerResize->setSingleShot(true);
    connect(timerResize, SIGNAL(timeout()), this, SLOT(slotTimerResize()));
    
    timerZoomWheel = new QTimer(this);
    assert(timerZoomWheel);
    timerZoomWheel->setSingleShot(true);
    connect(timerZoomWheel, SIGNAL(timeout()), this, SLOT(slotTimerZoomWheel()));
    deltaZoomWheel = 1.0;
    
    //---------------------------------------------------
    drawer = new MapDrawer(gshhsReader);
    assert(drawer);
    currentFileType = DATATYPE_NONE;
    
    //----------------------------------------------------------------------------
    showOrthodromie   = Util::getSetting("showOrthodromie", false).toBool();
    duplicateFirstCumulativeRecord = Util::getSetting("duplicateFirstCumulativeRecord", true).toBool();
    interpolateMissingRecords = Util::getSetting("interpolateMissingRecords", true).toBool();
    duplicateMissingWaveRecords = Util::getSetting("duplicateMissingWaveRecords", true).toBool();
    interpolateValues = Util::getSetting("interpolateValues", true).toBool();
    windArrowsOnGribGrid = Util::getSetting("windArrowsOnGribGrid", false).toBool();
    currentArrowsOnGribGrid = Util::getSetting("currentArrowsOnGribGrid", false).toBool();
    
    isEarthMapValid = false;
    mustRedraw = true;
    mustShowSpecialZone = false;
    firstDrawingIsDone = false;
    isResizing = false;
    pleaseWait = false;
    
    //---------------------------------------------------------------
    griddedPlot = nullptr;
    taskProgress = nullptr;

    //---------------------------------------------------------------
    // GPU canvas when a GL context is available; otherwise the classic
    // raster paintEvent keeps working (headless/CI, missing drivers).
    // The Options menu switches renderers at runtime ("mapUseOpenGL", off by
    // default while the GPU path is beta); QT_XYGRIB_NO_GL=1 stays a hard
    // override forcing the raster path.
    if (! qEnvironmentVariableIsSet ("QT_XYGRIB_NO_GL")
        && Util::getSetting ("mapUseOpenGL", false).toBool ()) {
        glMode = mapGLContextAvailable ();
    }
    if (glMode)
        createGLCanvas ();

    //---------------------------------------------------------------
    updateGraphicsParameters();
    setIsobarsStep(drawer->isobarsStep);
    
    isSelectionZoneEnCours = false;
    isDraggingMapEnCours = false;

    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    
    createCrossCursor ();

    setMouseLeftSelect(true);

    // Benchmark harness: drive a few redraws of the live map (unchanged
    // projection, then zoom in/out) and quit.
    if (glBench ()) {
        auto *driver = new QTimer (this);
        driver->setSingleShot (true);
        connect (driver, &QTimer::timeout, this, [this] () {
            if (glCanvas == nullptr) {
                qInfo () << "--- profile: raster path, no GL canvas ---";
                QCoreApplication::quit ();
                return;
            }
            qInfo () << "--- profile: redraw, same projection ---";
            mustRedraw = true;
            repaint ();
            for (int i = 0; i < 3; i++) {
                qInfo () << "--- profile: zoom in" << i + 1 << "---";
                slot_Zoom_In ();
                mustRedraw = true;
                repaint ();
            }
            for (int i = 0; i < 3; i++) {
                qInfo () << "--- profile: zoom out" << i + 1 << "---";
                slot_Zoom_Out ();
                mustRedraw = true;
                repaint ();
            }
            qInfo () << "--- profile: frames only ---";
            for (int i = 0; i < 5; i++)
                glCanvas->repaint ();
            // Leave the last render on the cached-base path, so a screenshot
            // taken during the hold window shows exactly that state.
            qInfo () << "--- profile: final cache-hit redraw ---";
            mustRedraw = true;
            repaint ();
            qInfo () << "--- profile: done ---";
            if (! qEnvironmentVariableIsSet ("XYGRIB_GL_HOLD"))
                QCoreApplication::quit ();
        });
        driver->start (9000);
    }
}
//-------------------------------------------
// (Re)create the GPU canvas and its selection overlay. Used by the
// constructor and when the renderer is switched on at runtime.
void Terrain::createGLCanvas ()
{
    glCanvas = new MapGLCanvas (this);
    glCanvas->setGeometry (rect ());
    glCanvas->onReady = [this] () {
        // The first paint may have run before the GL context existed;
        // upload the layers now. A re-created context also means the canvas
        // texture contents are gone, so the base layer must be re-uploaded
        // even if nothing about the view changed.
        invalidateGLCaches ();
        mustRedraw = true;
        update ();
    };
    glCanvas->show ();

    selOverlay = new SelectOverlay (this);
    selOverlay->setGeometry (rect ());
    selOverlay->drawFn = [this] (QPainter &pnt) { drawOverlay (pnt); };
    selOverlay->show ();

    // At startup the canvas was created before the POI children; when it
    // is switched on at runtime it is created last, so put it back under
    // them (the selection overlay stays just above the canvas).
    glCanvas->lower ();
}
//-------------------------------------------
// Switch between the GPU canvas and the classic software raster painter.
// The choice is persisted ("mapUseOpenGL"); QT_XYGRIB_NO_GL stays a hard
// override that keeps the raster path regardless of the setting.
void Terrain::setUseOpenGL (bool useGL)
{
    if (qEnvironmentVariableIsSet ("QT_XYGRIB_NO_GL")) {
        emit mapRendererChanged (false);   // hard override: raster only
        return;
    }
    if (useGL && ! glMode) {
        if (! mapGLContextAvailable ()) {
            emit mapRendererChanged (false);   // no usable GL 3.3 context
            return;
        }
    }
    Util::setSetting ("mapUseOpenGL", useGL);
    if (useGL == glMode)
        return;

    if (glWatchdog) {
        glWatchdog->stop ();
        glWatchdog->deleteLater ();
        glWatchdog = nullptr;
        glWatchdogArmed = false;
    }
    delete lastGLProj;           // the cached layers belong to the old renderer
    lastGLProj = nullptr;
    invalidateGLCaches ();         // the GL textures are gone with their context
    glShiftX = glShiftY = 0.0;

    if (useGL) {
        glMode = true;
        createGLCanvas ();
    }
    else {
        glMode = false;
        if (glCanvas) {
            glCanvas->hide ();
            glCanvas->deleteLater ();
            glCanvas = nullptr;
        }
        if (selOverlay) {
            selOverlay->hide ();
            selOverlay->deleteLater ();
            selOverlay = nullptr;
        }
    }

    isEarthMapValid = false;
    mustRedraw = true;
    pleaseWait = false;
    update ();
    if (selOverlay)
        selOverlay->update ();
    emit mapRendererChanged (glMode);
}
//-------------------------------------------
void Terrain::updateGraphicsParameters()
{            
    drawer->updateGraphicsParameters();
    if (griddedPlot)
        griddedPlot->updateGraphicsParameters();
    isEarthMapValid = false;
    mustRedraw = true;
    update();
}
//-------------------------------------------------------
void Terrain::createCrossCursor ()
{            
    //---------------------------------------------------
    // Define new cross cursor, more visible
    //---------------------------------------------------
/*		* B=1 and M=1 gives black.
        * B=0 and M=1 gives white.
        * B=0 and M=0 gives transparent.
        * B=1 and M=0 gives an XOR'd result.*/
    QPixmap *crossBits = new QPixmap(32,32);
    QBitmap *crossMask = new QBitmap(32,32);
    crossBits->fill(Qt::color0);
    crossMask->clear();
    QPainter pb (crossBits);
    QPainter pm (crossMask);
    QPen pen1(Qt::color1);
    pen1.setWidth(1);
    pb.setPen(pen1);
    pb.drawLine(6,16, 26,16);
    pb.drawLine(16,6, 16,26);
    pm.setPen(pen1);
     // black
    pm.drawLine(6,16, 26,16);
    pm.drawLine(16,6, 16,26);
    // white
    pm.drawLine(6,15, 26,15);
    pm.drawLine(6,17, 26,17);
    
    pm.drawLine(15,6, 15,26);
    pm.drawLine(17,6, 17,26);
    
    pb.end();
    pm.end();

    crossBits->setMask(*crossMask);
    myCrossCursor = QCursor(*crossBits);
    
    int v = 180;
    selectColor     = QColor(v,v,v);
    setCursor(myCrossCursor);
}

//-------------------------------------------------------
// Tracé récursif de la route orthodromique
void Terrain::draw_OrthodromieSegment(QPainter &pnt,
                            double x0,double y0, double x1,double y1,
                            int recurs
                            )
{
    if (recurs > 100)
        return;
    Orthodromie *ortho;
    int i0,j0, i1,j1, im,jm;
    double eps = 0.5;
    if (y0 > 90-eps) y0 = 90-eps;
    if (y0 <-90+eps) y0 =-90+eps;
    if (y1 > 90-eps) y1 = 90-eps;
    if (y1 <-90+eps) y1 =-90+eps;
    
    if (fabs(x0-x1)>180)  // il faut faire le tour du monde par derrière
    {
        if (x0 < x1) {
            draw_OrthodromieSegment(pnt, x1-360,y1, x0,y0, recurs+1);
            draw_OrthodromieSegment(pnt, x0+360,y0, x1,y1, recurs+1);
        }
        else {
            draw_OrthodromieSegment(pnt, x0-360,y0, x1,y1, recurs+1);
            draw_OrthodromieSegment(pnt, x1+360,y1, x0,y0, recurs+1);
        }
    }
    else
    {
        proj->map2screen(x0, y0, &i0, &j0);
        proj->map2screen(x1, y1, &i1, &j1);
        if (abs(i0-i1) > 10)
        {
            double xm, ym;
            
            ortho = new Orthodromie(x0, y0, x1, y1);
            ortho->getMidPoint(&xm, &ym);
            delete ortho;
            ortho = nullptr;
            
            xm *= 180.0/M_PI;
            ym *= 180.0/M_PI;
            while (ym > 90)
                ym -= 180;
            while (ym < -90)
                ym += 180;
            proj->map2screen(xm, ym, &im, &jm);
            //printf("%5d: (%5d %5d) (%5d %5d) (%5d %5d)      %f %f   %f %f\n",recurs,i0,j0, im,jm, i1,j1,x0,y0,x1,y1);
            draw_OrthodromieSegment(pnt, x0,y0, xm,ym, recurs+1);
            draw_OrthodromieSegment(pnt, xm,ym, x1,y1, recurs+1);
        }
        else {
                pnt.drawLine(i0,j0, i1,j1);
        }
    }
}

//-------------------------------------------------------
void Terrain::draw_Orthodromie(QPainter &pnt)
{
    draw_OrthodromieSegment(pnt, selX0, selY0, selX1, selY1);
}

//---------------------------------------------------------
void Terrain::indicateWaitingMap()
{
    pleaseWait = true;   // Affiche un message d'attente
}

//-------------------------------------------------------
//-------------------------------------------------------------------------------
Terrain::~Terrain ()
{
    delete lastGLProj;
    lastGLProj = nullptr;
}

//-------------------------------------------------------------------------------
void Terrain::setProjection(Projection *proj)
{ 
    this->proj = proj;
    proj->setScreenSize( width(), height());
    
    // Keep the setting cache up to date on every pan event, but only flush
    // the two QSettings files once the drag ends: syncing them on every
    // mouse move rewrote the INI/Native settings hundreds of times per
    // second during a drag.
    const bool syncProjection = !isDraggingMapEnCours;
    Util::setSetting("projectionCX", proj->getCX(), false);
    Util::setSetting("projectionCY", proj->getCY(), false);
    Util::setSetting("projectionScale",  proj->getScale(), syncProjection);
    
    QList<POI*> lpois = getListPOIs();
    for (auto lpoi : lpois) {
        lpoi->setProjection(proj);
    }

    if (glMode && glCanvas && glCanvas->hasScene () && lastGLProj) {
        const bool scaleChanged =
                !qFuzzyCompare (1.0 + lastGLProj->getScale (),
                                1.0 + proj->getScale ());
        if (!scaleChanged && proj->isCylindrical ()) {
            // Pan: on a cylindrical projection every map point moves by the
            // same screen delta, so the cached layers just get re-sampled
            // with an offset on the GPU - no CPU re-render at all.
            // Content displacement since the cached render: d = n - o.
            // The shader draws layer pixel c at screen c - margin - shift,
            // so shift = -d makes the content follow the cursor exactly
            // (and it is absolute, not accumulated per mouse event).
            const double clon = lastGLProj->getCX ();
            const double clat = lastGLProj->getCY ();
            int ox = 0, oy = 0, nx = 0, ny = 0;
            lastGLProj->map2screen (clon, clat, &ox, &oy);
            proj->map2screen (clon, clat, &nx, &ny);
            glShiftX = ox - nx;
            glShiftY = oy - ny;
            if (glProfile ())
                qInfo ().nospace () << "pan: delta " << glShiftX << ","
                                    << glShiftY << " (margin " << kGLMargin
                                    << ")";
            if (qFabs (glShiftX) <= kGLMargin && qFabs (glShiftY) <= kGLMargin) {
                const bool waitWasShown = pleaseWait;
                glCanvas->setShift (glShiftX, glShiftY);
                // Geometry is held in projection units, so it follows the new
                // centre through four uniforms - no re-upload, no re-projection.
                glSetView (proj);
                glCanvas->update ();
                pleaseWait = false;   // the pan needs no render: nothing to wait for
                // The selection/route overlay is drawn in screen space: it
                // must be refreshed when the projection moves. The cartouche
                // alone is fixed in screen space and its pixels are reused
                // by the backing store, so do not repaint the whole
                // translucent overlay on every pan event. (Never from
                // paintEvent: the translucent overlay would repaint the
                // parent and loop forever.)
                const bool overlayMoves =
                        (selX0 != selX1 && selY0 != selY1)
                        || (mustShowSpecialZone
                            && specialZoneX0 != specialZoneX1
                            && specialZoneY0 != specialZoneY1);
                if (selOverlay && (overlayMoves || waitWasShown))
                    selOverlay->update ();
                return;
            }
            glShiftX = glShiftY = 0.0;   // out of margin: re-render recenters
            if (glProfile ())
                qInfo () << "pan: out of margin -> full layer rebuild";
        } else {
            isEarthMapValid = false;     // zoom/quality change or non-cylindrical
        }
    } else {
        isEarthMapValid = false;
    }
    indicateWaitingMap();
    mustRedraw = true;
    update();
    if (selOverlay)
        selOverlay->update ();
}

//=========================================================
void Terrain::setDrawRivers(bool b) {
    if (drawer->showRivers != b) {
        drawer->showRivers = b;
        Util::setSetting("showRivers", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLonLatGrid(bool b) {
    if (drawer->showLonLatGrid != b) {
        drawer->showLonLatGrid = b;
        Util::setSetting("showLonLatGrid", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::slotTemperatureLabels(bool b) {
    if (drawer->showTemperatureLabels != b) {
        drawer->showTemperatureLabels = b;
        Util::setSetting("showTemperatureLabels", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawOrthodromie(bool b) {
    if (showOrthodromie != b) {
        showOrthodromie = b;
        Util::setSetting("showOrthodromie", b);
        mustRedraw = false;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawCountriesBorders(bool b) {
    if (drawer->showCountriesBorders != b) {
        drawer->showCountriesBorders = b;
        Util::setSetting("showCountriesBorders", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCountriesNames(bool b) {
    if (drawer->showCountriesNames != b) {
        drawer->showCountriesNames = b;
        Util::setSetting("showCountriesNames", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCitiesNamesLevel  (int level) {
    if (drawer->showCitiesNamesLevel != level) {
        drawer->showCitiesNamesLevel = level;
        Util::setSetting("showCitiesNamesLevel", level);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setWaveArrowsType  (int type) {
    if (drawer->showWaveArrowsType != type) {
        drawer->showWaveArrowsType = type;
        Util::setSetting("waveArrowsType", type);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setMapQuality (int q) {
    indicateWaitingMap();
    if (quality != q) {
        if (drawer->gshhsReader.get() == nullptr)
            return;
        quality = q;
        pleaseWait = true;
        //update();
        QCursor oldcursor = cursor();
        setCursor(Qt::WaitCursor);
            drawer->gshhsReader.get()->setUserPreferredQuality(q);
            isEarthMapValid = false;
            update();
        setCursor(oldcursor);
        pleaseWait = false;
    }
}
//-------------------------------------------------------
void Terrain::setDuplicateMissingWaveRecords (bool b) {
    if (duplicateMissingWaveRecords != b) {
        duplicateMissingWaveRecords = b;
        Util::setSetting("duplicateMissingWaveRecords", b);
        griddedPlot->duplicateMissingWaveRecords (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDuplicateFirstCumulativeRecord (bool b) {
    if (duplicateFirstCumulativeRecord != b) {
        duplicateFirstCumulativeRecord = b;
        Util::setSetting("duplicateFirstCumulativeRecord", b);
        griddedPlot->duplicateFirstCumulativeRecord (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setInterpolateMissingRecords (bool b) {
    if (interpolateMissingRecords != b) {
        interpolateMissingRecords = b;
        Util::setSetting("interpolateMissingRecords", b);
        griddedPlot->interpolateMissingRecords (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setInterpolateValues (bool b) {
    if (interpolateValues != b) {
        interpolateValues = b;
        Util::setSetting("interpolateValues", b);
        griddedPlot->setInterpolateValues (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setWindArrowsOnGribGrid (bool b) {
    if (windArrowsOnGribGrid != b) {
        windArrowsOnGribGrid = b;
        Util::setSetting("windArrowsOnGribGrid", b);
        griddedPlot->setWindArrowsOnGrid (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setColorMapData (const DataCode &dtc)
{
    //DBGQS (DataCodeStr::toString (dtc));
    if (drawer)
    {
        Util::setSetting ("colorMapData", DataCodeStr::serialize(dtc));
        drawer->setColorMapData (dtc);
        if (griddedPlot!=nullptr && griddedPlot->isReaderOk()) {
            griddedPlot->setUseJetStreamColorMap (
                        Util::getSetting("useJetStreamColorMap", false).toBool());
            griddedPlot->setUseGustColorAbsolute (
                        Util::getSetting("useAbsoluteGustSpeed", false).toBool());
        }
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCurrentArrowsOnGribGrid (bool b) {
    if (currentArrowsOnGribGrid != b) {
        currentArrowsOnGribGrid = b;
        Util::setSetting("currentArrowsOnGribGrid", b);
        griddedPlot->setCurrentArrowsOnGrid (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setColorMapSmooth (bool b) {
    if (drawer->colorMapSmooth != b) {
        drawer->colorMapSmooth = b;
        Util::setSetting("colorMapSmooth", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawCurrentArrows (bool b) {
    if (drawer->showCurrentArrows != b) {
        drawer->showCurrentArrows = b;
        Util::setSetting("showCurrentArrows", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawWindArrows (bool b) {
    if (drawer->showWindArrows != b) {
        drawer->showWindArrows = b;
        Util::setSetting("showWindArrows", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setBarbules (bool b) {
    if (drawer->showBarbules != b) {
        drawer->showBarbules = b;
        Util::setSetting("showBarbules", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setThinArrows (bool b) {
    bool actual = Util::getSetting("thinWindArrows", false).toBool();
    if (actual != b) {
        Util::setSetting("thinWindArrows", b);
        if (griddedPlot) {
            griddedPlot->updateGraphicsParameters ();
        }
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setGribGrid (bool b) {
    if (drawer->showGribGrid != b) {
        drawer->showGribGrid = b;
        Util::setSetting("showGribGrid", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setPressureMinMax (bool b) {
    if (drawer->showPressureMinMax != b) {
        drawer->showPressureMinMax = b;
        Util::setSetting("showPressureMinMax", b);
        mustRedraw = true;
        update();
    }
}

//-------------------------------------------------------
void Terrain::setDrawIsobars (bool b) {
    if (drawer->showIsobars != b) {
        drawer->showIsobars = b;
        Util::setSetting("showIsobars", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsobarsStep (double step)
{
    if (drawer->isobarsStep != step) {
        Util::setSetting("isobarsStep", step);
        drawer->isobarsStep = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsobarsLabels (bool b) {
    if (drawer->showIsobarsLabels != b) {
        drawer->showIsobarsLabels = b;
        Util::setSetting("showIsobarsLabels", b);
        mustRedraw = true;
        update();
    }
}
//=============================================================
void Terrain::setDrawIsotherms0 (bool b) {
    if (drawer->showIsotherms0 != b) {
        drawer->showIsotherms0 = b;
        Util::setSetting("showIsotherms0", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsotherms0Step (double step)
{
    if (drawer->isotherms0Step != step) {
        Util::setSetting("isotherms0Step", step);
        drawer->isotherms0Step = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms0Labels (bool b) {
    if (drawer->showIsotherms0Labels != b) {
        drawer->showIsotherms0Labels = b;
        Util::setSetting("showIsotherms0Labels", b);
        mustRedraw = true;
        update();
    }
}
//=================================================================
void Terrain::setIsotherms_Altitude (Altitude alt)
{
    if (drawer->isothermsAltitude != alt) {
        drawer->isothermsAltitude = alt;
        //DBGQS (AltitudeStr::toString (alt));
        Util::setSetting ("isothermsAltitude", AltitudeStr::serialize(alt));
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms (bool b) {
    if (drawer->showIsotherms != b) {
        drawer->showIsotherms = b;
        Util::setSetting("showIsotherms", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsotherms_Step (double step)
{
    if (drawer->isotherms_Step != step) {
        Util::setSetting("isotherms_Step", step);
        drawer->isotherms_Step = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms_Labels (bool b) {
    if (drawer->showIsotherms_Labels != b) {
        drawer->showIsotherms_Labels = b;
        Util::setSetting("showIsotherms_Labels", b);
        mustRedraw = true;
        update();
    }
}
//=================================================================
void Terrain::setLinesThetaE_Altitude (Altitude alt)
{
    if (drawer->linesThetaEAltitude != alt) {
        drawer->linesThetaEAltitude = alt;
        DBGQS (AltitudeStr::toString (alt));
        Util::setSetting ("linesThetaEAltitude", AltitudeStr::serialize(alt));
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLinesThetaE (bool b) {
    if (drawer->showLinesThetaE != b) {
        drawer->showLinesThetaE = b;
        Util::setSetting("showLinesThetaE", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setLinesThetaE_Step (double step) {
    if (drawer->linesThetaE_Step != step) {
        Util::setSetting("linesThetaE_Step", step);
        drawer->linesThetaE_Step = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLinesThetaE_Labels (bool b) {
    if (drawer->showLinesThetaE_Labels != b) {
        drawer->showLinesThetaE_Labels = b;
        Util::setSetting("showLinesThetaE_Labels", b);
        mustRedraw = true;
        update();
    }
}

//=================================================================
bool  Terrain::getSelectedRectangle(double *x0, double *y0, double *x1, double *y1)
{
    if (selX0!=selX1 && selY0!=selY1)
    {   // Si nécessaire, réoriente le rectangle sélectionné
        if (selX0 > selX1) {
            *x0 = selX1;
            *x1 = selX0;
        }
        else {
            *x0 = selX0;
            *x1 = selX1;
        }
        if (selY0 < selY1) {
            *y0 = selY0;
            *y1 = selY1;
        }
        else {
            *y0 = selY1;
            *y1 = selY0;
        }
        return true;
    }
    else {
        return false;
    }
}
//---------------------------------------------------------
bool  Terrain::getSelectedLine(double *x0, double *y0, double *x1, double *y1)
{
    *x0 = selX0;
    *x1 = selX1;
    *y0 = selY0;
    *y1 = selY1;
    return true;
}
//---------------------------------------------------------
bool  Terrain::getGribFileRectangle(double *x0, double *y0, double *x1, double *y1)
{
    if (griddedPlot) {
        if (griddedPlot->isReaderOk()) {
            return griddedPlot->getReader()->getZoneExtension (x0,y0, x1,y1);
        }
    }
    return false;
}

//---------------------------------------------------------
// Grib files or ...
//---------------------------------------------------------
FileDataType Terrain::loadMeteoDataFile (const QString& fileName, bool zoom)
{
    indicateWaitingMap();
    m_loading = true;
    struct LoadingGuard { bool& f; ~LoadingGuard () { f = false; } } lg{m_loading};
    currentFileType = DATATYPE_NONE;
    bool ok = false;
    
    taskProgress = new LongTaskProgress (this);
    assert (taskProgress);
    taskProgress->continueDownload = true;
    
    if (griddedPlot != nullptr) {
        delete griddedPlot;
        griddedPlot = nullptr;
    }
    taskProgress->setMessage (LongTaskMessage::LTASK_OPEN_FILE);
    taskProgress->setValue (0);
    //--------------------------------------------------------
    // Ouverture du fichier
    //--------------------------------------------------------
    int nbrecs;
    {
        ZUFILE *file = zu_open (qPrintable(fileName), "rb", ZU_COMPRESS_AUTO);
        if (file == nullptr) {
            erreur("Can't open file: %s", qPrintable(fileName));
            taskProgress->setVisible (false);
            delete taskProgress;
            taskProgress = nullptr;
            return DATATYPE_NONE;
        }
        GribReader r;
        QObject::connect(taskProgress, &LongTaskProgress::canceled, &r, &LongTaskMessage::cancel);
        nbrecs = r.countGribRecords (file);
        zu_close(file);
    }

    //----------------------------------------------
    GriddedPlotter  *griddedPlot_Temp = nullptr;
    if (nbrecs>0 && !ok && taskProgress->continueDownload) {	// try to load a GRIB file
        //DBGQS("try to load a GRIB file: "+fileName);
        taskProgress->setWindowTitle (tr("Open file")+" GRIB");
        taskProgress->setVisible (true);
        taskProgress->setValue (0);
        griddedPlot_Temp = new GribPlot ();
        assert(griddedPlot_Temp);
        griddedPlot_Temp->loadFile (fileName, taskProgress, nbrecs);    // GRIB file ?
        if (griddedPlot_Temp->isReaderOk()) {
            currentFileType = DATATYPE_GRIB;
            ok = true;
        }
        else {
            delete griddedPlot_Temp;
            griddedPlot_Temp = nullptr;
        }
    }
    taskProgress->setVisible (false);
    
    griddedPlot = griddedPlot_Temp;
    if (ok) {	// initializes data plotter
        switch (currentFileType) {
            case DATATYPE_GRIB :
                griddedPlot_Temp->setInterpolateValues (interpolateValues);
                griddedPlot_Temp->setWindArrowsOnGrid  (windArrowsOnGribGrid);
                griddedPlot_Temp->setCurrentArrowsOnGrid  (currentArrowsOnGribGrid);
                griddedPlot_Temp->interpolateMissingRecords (interpolateMissingRecords);
                griddedPlot_Temp->duplicateFirstCumulativeRecord (duplicateFirstCumulativeRecord);
                griddedPlot_Temp->duplicateMissingWaveRecords (duplicateMissingWaveRecords);
                griddedPlot_Temp->setCurrentDateClosestFromNow ();
                griddedPlot_Temp->setUseJetStreamColorMap (
                                Util::getSetting("useJetStreamColorMap", false).toBool());
                griddedPlot_Temp->setUseGustColorAbsolute (
                                Util::getSetting("useAbsoluteGustSpeed", false).toBool());

                break;
            default :
                break;
        }
    }
    else {
        //DBG("ERROR: unknown file type");
    }
    
    isSelectionZoneEnCours = false;
    isDraggingMapEnCours = false;
    selX0 = selY0 = 0;
    selX1 = selY1 = 0;
    isEarthMapValid = false;
    mustRedraw = true;
    if (zoom) {
        zoomOnFileZone();    // Zoom sur la zone couverte par le fichier GRIB
    }

    drawer -> initGraphicsParameters(); // reset the map drawer to app settings

    update();

    bool cancelled = ! taskProgress->continueDownload;
    delete taskProgress;
    taskProgress = nullptr;
    
    if (cancelled)
        return DATATYPE_CANCELLED;

    return currentFileType;
}

//---------------------------------------------------------
GriddedPlotter *Terrain::getGriddedPlotter ()
{
    if (currentFileType == DATATYPE_GRIB) {
        return griddedPlot;
    }
    return nullptr;
}

//---------------------------------------------------------
void   Terrain::closeMeteoDataFile()
{
    if (griddedPlot != nullptr) {
        delete griddedPlot;
        griddedPlot = nullptr;
    }
    currentFileType = DATATYPE_NONE;
    mustRedraw = true;
    update();
}

//---------------------------------------------------------
void Terrain::zoomOnFileZone ()
{
    double x0,y0, x1,y1;
    bool ok = false;
    if (currentFileType == DATATYPE_GRIB) {
        if (griddedPlot!=nullptr && griddedPlot->isReaderOk()) {
            ok = griddedPlot->getReader()->getZoneExtension(&x0,&y0, &x1,&y1);
        }
    }

    if (ok)	{
        this->zoomOnZone (x0, y0, x1, y1);
    }
}
//---------------------------------------------------------
void  Terrain::setSpecialZone  (double x0, double y0, double x1, double y1)
{
    double tmp;
    if (x0 > y0) {
        tmp=x0; x0=x1; x1=tmp;
    }
    if (y0 > y0) {
        tmp=y0; y0=y1; y1=tmp;
    }
    specialZoneX0 = x0;
    specialZoneY0 = y0;
    specialZoneX1 = x1;
    specialZoneY1 = y1;

    // we need to show the special zone after selecting it
    zoomOnZone(x0, y0, x1, y1);
}

//---------------------------------------------------------
void  Terrain::showSpecialZone (bool b)
{
    if (mustShowSpecialZone == b)
        return;
    mustShowSpecialZone = b;
    update();
    if (selOverlay)
        selOverlay->update ();
}

//---------------------------------------------------------
void Terrain::zoomOnZone (double x0, double y0, double x1, double y1)
{
    DBG("zoom on x0 %f x1 %f\n", x0, x1);
    double mh, mv;
    if (x0 > x1) {
        x0 -= 360.;
        DBG("NEW zoom on x0 %f x1 %f\n", x0, x1);
    }
    mh = fabs(x0-x1)*0.05;
    mv = fabs(y0-y1)*0.05;
    proj->setVisibleArea (x0-mh,y0-mv, x1+mh,y1+mv);
    setProjection (proj);
}

//---------------------------------------------------------
void Terrain::slotMustRedraw()
{
    indicateWaitingMap();
    isEarthMapValid = false;
    mustRedraw = true;
    update();
}
//---------------------------------------------------------
void Terrain::setCurrentDate(time_t t)
{
    if (griddedPlot->getCurrentDate() != t)
    {
        indicateWaitingMap();
        griddedPlot->setCurrentDate(t);
        mustRedraw = true;
        update();
    }
}


//---------------------------------------------------------
// Events
//---------------------------------------------------------
//---------------------------------------------------------
void Terrain::enterEvent (QEvent * /*e*/) {
//printf("enter\n");
    enterCursor = cursor();
    setCursor(primaryCursor);
}
//---------------------------------------------------------
void Terrain::leaveEvent (QEvent * e) {
//printf("leave\n");
    emit mouseLeave (e);
    setCursor(enterCursor);
}

//---------------------------------------------------------
void  Terrain::keyPressEvent (QKeyEvent *e)
{
//printf("Terrain::keyPressEvent\n");
    keyModifiers = e->modifiers();
    if (keyModifiers == Qt::ControlModifier) {
        setCursor(controlCursor);
    }
    else if (keyModifiers == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    }
    else {
        setCursor(primaryCursor);
    }
}
//---------------------------------------------------------
void  Terrain::keyReleaseEvent (QKeyEvent *e)
{
//printf("keyReleaseEvent\n");
    keyModifiers = e->modifiers();
    if (keyModifiers == Qt::ControlModifier) {
        setCursor(controlCursor);
    }
    else if (keyModifiers == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    }
    else {
        setCursor(primaryCursor);
    }
}
//---------------------------------------------------------
void  Terrain::wheelEvent(QWheelEvent * e)
{
//printf("wheelEvent\n");
    double k = 1 + .002 * e->angleDelta().y();
    
    if (e->angleDelta().y() != 0) {
        deltaZoomWheel *= k;
        // Zoom around the cursor: remember the position under it now and
        // put that map point back there after the scale change.
        zoomAnchorX = e->position().toPoint().x();
        zoomAnchorY = e->position().toPoint().y();
    }
    else {
        e->ignore();
        return;
    }

    // Le timer évite les multiples update() pendant les changements de taille
    timerZoomWheel->stop();	 // pas d'update() tout de suite
    timerZoomWheel->start(10); // update() seulement après une petite inactivité
}
//---------------------------------------------------------
void Terrain::slotTimerZoomWheel () {
    if (deltaZoomWheel != 1) {
        double lon = 0, lat = 0;
        const bool anchor = zoomAnchorX >= 0 && zoomAnchorY >= 0;
        if (anchor)
            proj->screen2map (zoomAnchorX, zoomAnchorY, &lon, &lat);
        proj->zoom(deltaZoomWheel);
        if (anchor)
            proj->setMapPointInScreen (lon, lat, zoomAnchorX, zoomAnchorY);
        deltaZoomWheel = 1;
        setProjection(proj);
    }
}


//---------------------------------------------------------
void Terrain::mousePressEvent (QMouseEvent * e) {
//printf("press\n");
    if (e->button() == Qt::LeftButton)
    {
        // Début de sélection de zone rectangulaire
        if (e->modifiers() == Qt::ControlModifier) {
        // TODO use  tiles to drag map
            setCursor(controlCursorClick);

            if (isMouseLeftSelect) {
                isDraggingMapEnCours = true;
            } else {
                isSelectionZoneEnCours = true;
            }

        } else if (e->modifiers() == Qt::ShiftModifier) {
            setCursor(shiftCursorClick);

            isSelectionZoneEnCours = true;
        } else {
            setCursor(primaryCursorClick);

            if (isMouseLeftSelect) {
                isSelectionZoneEnCours = true;
            } else {
                isDraggingMapEnCours = true;
            }
        }
        proj->screen2map(e->position().toPoint().x(),e->position().toPoint().y(), &selX1, &selY1);
        selX0 = selX1;
        selY0 = selY1;
        globalX0 = e->globalPosition().toPoint().x();
        globalY0 = e->globalPosition().toPoint().y();
        lastMouseX = e->position().toPoint().x();
        lastMouseY = e->position().toPoint().y();
        update();
    }
}
//---------------------------------------------------------
void Terrain::mouseReleaseEvent (QMouseEvent * e) {
    double x0, y0, x1, y1;
    
    globalX0 = 0;
    globalY0 = 0;

    if (e->modifiers() == Qt::ControlModifier) {
        setCursor(controlCursor);
    } else if (e->modifiers() == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    } else {
        setCursor(primaryCursor);
    }
    
    if (isDraggingMapEnCours)
    {
        // TODO use  tiles to drag map
        isDraggingMapEnCours = false;
        setProjection (proj);
        emit mouseMoved(e);   // refresh the data panel once the drag ends
    }
    if (isSelectionZoneEnCours)
    {
        isSelectionZoneEnCours = false;
        if (selOverlay)
            selOverlay->update ();
        else
            update ();
        proj->screen2map(e->position().toPoint().x(),e->position().toPoint().y(), &selX1, &selY1);
        if (getSelectedRectangle(&x0,&y0, &x1,&y1))
        {
            emit selectionOK(x0, y0, x1, y1);
            // Zoom sur la sélection si Shift appuyé
            if (e->modifiers() == Qt::ShiftModifier) {
                this->slot_Zoom_Sel();
            }
        }
        else {
            emit mouseClicked(e);
        }
    }
    else {
        emit mouseClicked(e);
    }
}

//---------------------------------------------------------
void Terrain::mouseMoveEvent (QMouseEvent * e) 
{
    if (isDraggingMapEnCours)
    {
        // TODO use  tiles to drag map
        double x0, y0, x1, y1;
        int mx = lastMouseX-e->position().toPoint().x();
        int my = lastMouseY-e->position().toPoint().y();
        proj->screen2map (mx, my,  &x0, &y0);
        proj->screen2map (mx+width(), my+height(),  &x1, &y1);
        proj->setVisibleArea (x0,y0, x1,y1);
        setProjection (proj);
    }
    else if (isSelectionZoneEnCours)
    {
        proj->screen2map (e->position().toPoint().x(),e->position().toPoint().y(), &selX1, &selY1);
        update();	// draw selection rectangle
        if (selOverlay)
            selOverlay->update ();
    }
    
    lastMouseX = e->position().toPoint().x();
    lastMouseY = e->position().toPoint().y();
    emit mouseMoved(e);
}
//---------------------------------------------------------
void Terrain::setMouseLeftSelect(bool isSelect)
{
    // sets whether the primary (unmodified) left mouse click is select [true] or pan (drag) [false]
    // also sets the appropriate cursors according to the isSelect value
    // sets up shift cursor, so that all cursor setting is in one place

    primaryCursor = (isSelect) ? myCrossCursor : Qt::OpenHandCursor;
    primaryCursorClick = (isSelect) ? myCrossCursor : Qt::ClosedHandCursor;
    controlCursor = (isSelect) ? Qt::OpenHandCursor : myCrossCursor;
    controlCursorClick = (isSelect)? Qt::ClosedHandCursor : myCrossCursor;

    shiftCursor = Qt::UpArrowCursor;
    shiftCursorClick = Qt::UpArrowCursor;

    isMouseLeftSelect = isSelect;
}

//---------------------------------------------------------
void Terrain::resizeEvent (QResizeEvent * /*e*/)
{
    static int cpt = 0;
    cpt ++;
    
    indicateWaitingMap();

    int W = width();
    int H = height();
    double x, y;
    proj->screen2map(0, 0, &x, &y);	// position du coin haut-gauche
    proj->setScreenSize(W, H);
    
    if (cpt > 1) {   // pas de repositionnement lors de l'ouverture (1er resize)
        proj->setMapPointInScreen(x,y, 0,0); // coin haut-gauche fixe
    }
    if (glCanvas) {
        glCanvas->setGeometry (0, 0, W, H);
        selOverlay->setGeometry (0, 0, W, H);
    }
    isResizing = true;
    
    // Le timer évite les multiples update() pendant les changements de taille
    timerResize->stop();	 // pas d'update() tout de suite
    timerResize->start(100); // update() seulement après une petite inactivité
}
//---------------------------------------------------------
void Terrain::slotTimerResize () {
    if (isResizing) {
        isEarthMapValid = false;
        mustRedraw = true;
        isResizing = false;
        update();
    }
}

//-------------------------------------------------------------------------------
// Everything drawn on top of the map scene: zone selection rectangle,
// orthodrome line, special-zone highlight and the "please wait" box. In GL
// mode this is painted by the SelectOverlay child, so it never forces a map
// re-render; in raster mode paintEvent calls it directly at the end of the
// frame (with the cartouche already in the cached map image).
//-------------------------------------------------------------------------------
void Terrain::drawOverlay (QPainter &pnt, bool withCartouche)
{
    // Cartouche: an annotation on top of the map, so it must not pan with
    // the layers (the raster path draws it into the map image instead).
    if (withCartouche && drawCartouche && griddedPlot != nullptr
        && currentFileType == DATATYPE_GRIB) {
        drawer->draw_Cartouche_Gridded (pnt, proj, griddedPlot);
    }

    if (selX0 != selX1 && selY0 != selY1) {
        pnt.setPen (selectColor);
        pnt.setBrush (QColor (100, 100, 100, 80));
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        proj->map2screen (selX0, selY0, &x0, &y0);
        proj->map2screen (selX1, selY1, &x1, &y1);
        pnt.drawRect (x0, y0, x1 - x0, y1 - y0);
        if (showOrthodromie) {
            QPen penLine (Qt::white);
            penLine.setWidthF (1.6);
            pnt.setPen (penLine);
            draw_Orthodromie (pnt);
        }
    }

    if (mustShowSpecialZone
        && specialZoneX0 != specialZoneX1 && specialZoneY0 != specialZoneY1) {
        pnt.setPen (QColor (Qt::white));
        pnt.setBrush (QColor (80, 80, 80, 50));
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        proj->map2screen (specialZoneX0, specialZoneY0, &x0, &y0);
        proj->map2screen (specialZoneX1, specialZoneY1, &x1, &y1);
        pnt.drawRect (x0, y0, x1 - x0, y1 - y0);
    }

    if (pleaseWait) {
        // Write the message "please wait..." on the map
        QFont fontWait = Font::getFont (FONT_MapWait);
        QFontMetrics fmet (fontWait);
        pnt.setPen (QColor (Qt::white));
        pnt.setFont (fontWait);
        pnt.setBrush (QColor (80, 80, 80, 80));
        const QString txt = tr ("  Please wait...  ");
        QRect rect = fmet.boundingRect (txt);
        rect.moveTo (20, 20);
        pnt.drawRect (rect);
        pnt.drawText (rect, Qt::AlignHCenter | Qt::AlignVCenter, txt);
    }
}

//-------------------------------------------------------------------------------
// Cache keys. The geometry cache is keyed on the projection-space identity
// (everything projUnits() depends on), the coastline detail level and the map
// display settings: none of them change while the user pans, zooms within a
// detail level or steps through forecast dates. The place-name layer is a
// raster, so it additionally depends on the view and on the layer size.
//-------------------------------------------------------------------------------
bool Terrain::glGeomKeyMatches () const
{
    const GLGeomCache& c = glGeom;
    if (!c.valid || drawer == nullptr || proj == nullptr)
        return false;
    GshhsReader* gshhs = drawer->getGshhsReader ();
    if (c.key != proj->projKey ()
        || c.quality != (gshhs != nullptr ? gshhs->getQuality () : -1))
        return false;
    if (c.borders != drawer->showCountriesBorders
        || c.rivers != drawer->showRivers)
        return false;
    return c.sea == drawer->getSeaColor ()
        && c.land == drawer->getLandColor ()
        && c.coast == drawer->getSeaBordersPen ().color ()
        && c.bordersCol == drawer->getBoundariesPen ().color ()
        && c.riversCol == drawer->getRiversPen ().color ()
        && qFuzzyCompare (c.coastW, float (qMax (0.5, drawer->getSeaBordersPen ().widthF ())))
        && qFuzzyCompare (c.bordersW, float (qMax (0.5, drawer->getBoundariesPen ().widthF ())))
        && qFuzzyCompare (c.riversW, float (qMax (0.5, drawer->getRiversPen ().widthF ())));
}

//-------------------------------------------------------------------------------
// The label atlas: one rasterized bitmap per (string, font), packed into a
// single texture. It grows on demand and is only re-uploaded when it changed.
//-------------------------------------------------------------------------------
void Terrain::LabelAtlas::reset ()
{
    image = QImage (1024, 1024, QImage::Format_ARGB32_Premultiplied);
    image.fill (qRgba (0, 0, 0, 0));
    entries.clear ();
    penX = penY = 1;
    rowH = 0;
    dirty = true;
}

//-------------------------------------------------------------------------------
QRect Terrain::LabelAtlas::add (const QString& key, const QString& text,
                                const QFont& font, bool dot)
{
    auto it = entries.constFind (key);
    if (it != entries.constEnd ())
        return it.value ();
    if (image.isNull ())
        reset ();

    QFontMetrics fm (font);
    QRect br = dot ? QRect (0, 0, 5, 5) : fm.boundingRect (text);
    const int w = qMax (1, br.width ());
    const int h = qMax (1, br.height ());
    if (w + 2 > image.width ())
        return QRect ();            // wider than the atlas: skip
    if (penX + w + 1 > image.width ()) {
        penX = 1;
        penY += rowH + 1;
        rowH = 0;
    }
    if (penY + h + 1 > image.height ()) {
        if (image.height () >= 4096) {
            reset ();               // start over: the strings are re-added
        } else {
            QImage bigger (image.width (), image.height () * 2,
                           QImage::Format_ARGB32_Premultiplied);
            bigger.fill (qRgba (0, 0, 0, 0));
            QPainter pa (&bigger);
            pa.drawImage (0, 0, image);
            pa.end ();
            image = bigger;
            dirty = true;
        }
    }
    if (penY + h + 1 > image.height ())
        return QRect ();

    QRect px (penX, penY, w, h);
    {
        QPainter pa (&image);
        pa.setRenderHint (QPainter::TextAntialiasing, true);
        pa.setRenderHint (QPainter::Antialiasing, true);
        if (dot) {
            pa.setPen (Qt::NoPen);
            pa.setBrush (Qt::white);
            pa.drawEllipse (px);
        } else {
            pa.setFont (font);
            pa.setPen (Qt::white);
            pa.drawText (penX - br.x (), penY - br.y (), text);
        }
    }
    entries.insert (key, px);
    penX += w + 1;
    rowH = qMax (rowH, h);
    dirty = true;
    return px;
}

//-------------------------------------------------------------------------------
bool Terrain::labelAtlasEntry (const MapLabel& lbl, QRect *px)
{
    const bool dot = lbl.text.isEmpty ();
    if (dot) {
        *px = labelAtlas.add ("dot", QString (), QFont (), true);
        return ! px->isEmpty ();
    }
    const QFont font = Font::getFont (lbl.fontCode);
    const QString key = lbl.text + QChar (0x1f) + font.toString ();
    *px = labelAtlas.add (key, lbl.text, font);
    return ! px->isEmpty ();
}

//-------------------------------------------------------------------------------
// Coast/border/river rings in projection units (Projection::projUnits), i.e.
// in a space that does not depend on the view centre or scale. Built once per
// (projection, coastline detail level, display settings): a pan or a zoom then
// only moves shader uniforms instead of walking the whole GSHHS set again.
//
// The fills are *not* tessellated here - only the polygons actually drawn get
// them (see uploadGLGeometry), because a zoomed-in view of a continent has
// tens of thousands of off-screen rings.
//-------------------------------------------------------------------------------
void Terrain::buildGLGeometry ()
{
    glGeom = GLGeomCache ();
    GshhsReader* gshhs = (drawer != nullptr) ? drawer->getGshhsReader ()
                                             : nullptr;
    if (drawer == nullptr || proj == nullptr || gshhs == nullptr
        || gshhs->usesRangsReader ())
        return;

    glGeom.key = proj->projKey ();
    glGeom.quality = gshhs->getQuality ();
    glGeom.borders = drawer->showCountriesBorders;
    glGeom.rivers = drawer->showRivers;
    glGeom.sea = drawer->getSeaColor ();
    glGeom.land = drawer->getLandColor ();
    glGeom.coast = drawer->getSeaBordersPen ().color ();
    glGeom.bordersCol = drawer->getBoundariesPen ().color ();
    glGeom.riversCol = drawer->getRiversPen ().color ();
    glGeom.coastW = float (qMax (0.5, drawer->getSeaBordersPen ().widthF ()));
    glGeom.bordersW = float (qMax (0.5, drawer->getBoundariesPen ().widthF ()));
    glGeom.riversW = float (qMax (0.5, drawer->getRiversPen ().widthF ()));
    if (proj->isCylindrical ()) {
        // Longitude wrap of the projection space. Cylindrical projections move
        // by a constant amount per 360 degrees, so the same ring drawn at
        // u, u +/- period covers the whole visible window while panning.
        double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        proj->projUnits (0.0, 0.0, &u0, &v0);
        proj->projUnits (360.0, 0.0, &u1, &v1);
        glGeom.period = u1 - u0;
    }

    const QColor land = drawer->getLandColor ();
    const QColor sea  = drawer->getSeaColor ();
    auto buildRings = [&] (std::vector<GLGeomPoly>& out,
                           const std::vector<GshhsPolygon*>& lst,
                           const QColor& fillCol) {
        for (GshhsPolygon* pol : lst) {
            if (pol == nullptr || !pol->isOk ())
                continue;
            bool nullPoint = false;
            // lsPoints holds the polar "rectangle through the pole" synthetic
            // points as well; n is only the original file point count.
            const size_t ptCount = pol->lsPoints.size ();
            for (size_t i = 0; i < ptCount; i++) {
                if (pol->lsPoints[i] == nullptr) {
                    nullPoint = true;
                    break;
                }
            }
            if (nullPoint || ptCount < 3)
                continue;
            GLGeomPoly gp;
            gp.src = pol;
            gp.fillCol = fillCol;
            gp.ring.resize (2 * ptCount);
            gp.umin = 1e30; gp.vmin = 1e30;
            gp.umax = -1e30; gp.vmax = -1e30;
            for (size_t i = 0; i < ptCount; i++) {
                double u = 0, v = 0;
                proj->projUnits (pol->lsPoints[i]->lon,
                                 pol->lsPoints[i]->lat, &u, &v);
                gp.ring[2 * i + 0] = float (u);
                gp.ring[2 * i + 1] = float (v);
                gp.umin = qMin (gp.umin, u);
                gp.umax = qMax (gp.umax, u);
                gp.vmin = qMin (gp.vmin, v);
                gp.vmax = qMax (gp.vmax, v);
            }
            gp.built = true;
            out.push_back (std::move (gp));
        }
    };

    for (int level = 1; level <= 4; level++) {
        buildRings (glGeom.landPoly, gshhs->polygonsAtLevel (level),
                    (level == 1 || level == 3) ? land : sea);
    }
    if (drawer->showCountriesBorders)
        buildRings (glGeom.borderPoly, gshhs->polygonsBoundaries (),
                    drawer->getSeaBordersPen ().color ());
    if (drawer->showRivers)
        buildRings (glGeom.riverPoly, gshhs->polygonsRivers (),
                    drawer->getSeaBordersPen ().color ());
    if (glProfile ()) {
        auto count = [] (const std::vector<GLGeomPoly>& v) {
            size_t n = 0;
            for (const GLGeomPoly& g : v) n += g.ring.size () / 2;
            return n;
        };
        qInfo ().nospace () << "  geom build: land=" << glGeom.landPoly.size ()
                            << " (" << count (glGeom.landPoly) << " pts), borders="
                            << glGeom.borderPoly.size () << " ("
                            << count (glGeom.borderPoly) << "), rivers="
                            << glGeom.riverPoly.size () << " ("
                            << count (glGeom.riverPoly) << ")";
    }
    glGeom.valid = !glGeom.landPoly.empty ();
    glGeomUploaded = false;      // the buffer no longer matches the cache
}

//-------------------------------------------------------------------------------
// Uploads the geometry that intersects the pannable area (widget + kGLMargin)
// to the canvas. This is a cull pass plus a memcpy of vertices that were
// projected once by buildGLGeometry(): no map2screen, no tessellation of the
// whole world. A pan reuses whatever is already on the GPU (the geometry is
// placed by uniforms, so it moves with the map without being touched).
//-------------------------------------------------------------------------------
void Terrain::uploadGLGeometry (Projection *view, bool full)
{
    if (glCanvas == nullptr)
        return;
    if (!glGeom.valid)
        buildGLGeometry ();

    std::vector<float>        fill;
    std::vector<LineInstance> strokes;

    double sx = 0, sy = 0;
    view->screenScales (&sx, &sy);
    const double cx = view->getCX (), cy = view->getCY ();
    // The view transform is affine in (u,v), so the padded screen window is an
    // axis-aligned rectangle in projection space too. The buffer is uploaded
    // with a pad of three margins while the reuse test only needs one: the
    // geometry already on the GPU then survives a couple of out-of-margin pans
    // without being re-uploaded (it is view-independent, only the view
    // uniforms move).
    const double duUp = 0.5 * (double (width ())  + 8 * kGLMargin)
                       / (sx != 0 ? sx : 1.0);
    const double dvUp = 0.5 * (double (height ()) + 8 * kGLMargin)
                       / (sy != 0 ? sy : 1.0);
    const double u0 = cx - duUp, u1 = cx + duUp;
    const double v0 = cy - dvUp, v1 = cy + dvUp;
    const double du = 0.5 * (double (width ())  + 2 * kGLMargin)
                       / (sx != 0 ? sx : 1.0);
    const double dv = 0.5 * (double (height ()) + 2 * kGLMargin)
                       / (sy != 0 ? sy : 1.0);
    if (!full && glGeomUploaded
        && cx - du >= glGeomU0 && cx + du <= glGeomU1
        && cy - dv >= glGeomV0 && cy + dv <= glGeomV1)
        return;             // the GPU buffer already covers this view

    // Fill of a whole ring, tessellated once per cache. Ear clipping is
    // superlinear in the point count, so this is the expensive part of a
    // zoom that changes the detail level - but it happens once per polygon,
    // never per view.
    auto ensureFill = [&] (GLGeomPoly& gp) {
        if (gp.fillDone)
            return;
        gp.fillDone = true;
        const size_t n = gp.ring.size () / 2;
        if (n < 3)
            return;
        std::vector<double> ring (gp.ring.begin (), gp.ring.end ());
        const std::vector<uint32_t>& tris = EarCut::clip (ring);
        const float cr = gp.fillCol.redF (), cg = gp.fillCol.greenF ();
        const float cb = gp.fillCol.blueF (), ca = gp.fillCol.alphaF ();
        gp.fill.reserve (3 * tris.size () * 2);
        for (size_t t = 0; t + 2 < tris.size (); t += 3) {
            bool ok = true;
            for (int k = 0; k < 3; k++)
                if (tris[t + size_t (k)] >= n)
                    ok = false;
            if (! ok)
                continue;
            for (int k = 0; k < 3; k++) {
                const size_t vi = tris[t + size_t (k)];
                gp.fill.push_back (gp.ring[2 * vi + 0]);
                gp.fill.push_back (gp.ring[2 * vi + 1]);
                gp.fill.push_back (cr);
                gp.fill.push_back (cg);
                gp.fill.push_back (cb);
                gp.fill.push_back (ca);
            }
        }
    };

    // GSHHS stores the coast rings closed but the borders and rivers as open
    // polylines (often just two points per river); closing those drew every
    // river segment twice, once in each direction.
    auto ensureStroke = [&] (GLGeomPoly& gp, const QColor& col, float width,
                             bool closed) {
        if (gp.strokeDone)
            return;
        gp.strokeDone = true;
        const size_t n = gp.ring.size () / 2;
        if (n < 2)
            return;
        gp.stroke.reserve (n);
        const bool ant = gp.src != nullptr && gp.src->isAntarctic ();
        const size_t last = closed ? n : n - 1;
        // The reader completes the Antarctic ring with synthetic edges along
        // the 0 and 360 meridians and the pole. GsshDrawLines skips those
        // (it strokes points 1..n-2 as an open polyline); stroke the same
        // span here instead of drawing two straight lines through Antarctica.
        const size_t first = ant ? 1 : 0;
        const size_t stop = ant ? (n > 2 ? n - 2 : 0) : last;
        for (size_t i = first; i < stop; i++) {
            const size_t j = (i + 1) % n;
            if (gp.ring[2 * i + 0] == gp.ring[2 * j + 0]
                && gp.ring[2 * i + 1] == gp.ring[2 * j + 1])
                continue;
            gp.stroke.push_back (LineInstance { gp.ring[2 * i + 0],
                                                gp.ring[2 * i + 1],
                                                gp.ring[2 * j + 0],
                                                gp.ring[2 * j + 1],
                                                uint8_t (col.red ()),
                                                uint8_t (col.green ()),
                                                uint8_t (col.blue ()),
                                                uint8_t (col.alpha ()),
                                                width });
        }
    };

    auto append = [&] (std::vector<GLGeomPoly>& polys, const QColor& strokeCol,
                       float strokeWidth, bool withFill, bool closed, bool cull) {
        for (GLGeomPoly& gp : polys) {
            if (!gp.built)
                continue;
            const int shifts = (glGeom.period != 0.0) ? 1 : 0;
            for (int shift = -shifts; shift <= shifts; shift++) {
                const double su = glGeom.period * shift;
                if (cull && (gp.umax + su < u0 || gp.umin + su > u1
                             || gp.vmax < v0 || gp.vmin > v1))
                    continue;
                if (withFill) {
                    ensureFill (gp);
                    for (size_t i = 0; i + 5 < gp.fill.size (); i += 6) {
                        fill.push_back (gp.fill[i] + float (su));
                        fill.push_back (gp.fill[i + 1]);
                        fill.push_back (gp.fill[i + 2]);
                        fill.push_back (gp.fill[i + 3]);
                        fill.push_back (gp.fill[i + 4]);
                        fill.push_back (gp.fill[i + 5]);
                    }
                }
                ensureStroke (gp, strokeCol, strokeWidth, closed);
                for (const LineInstance& s : gp.stroke) {
                    // Line segments (borders/rivers) off the padded view are
                    // dropped: unlike the fills, that test is exact and can
                    // never leave a hole.
                    if (cull && ((s.x0 + su < u0 && s.x1 + su < u0)
                        || (s.x0 + su > u1 && s.x1 + su > u1)
                        || (s.y0 < v0 && s.y1 < v0)
                        || (s.y0 > v1 && s.y1 > v1)))
                        continue;
                    strokes.push_back (LineInstance { s.x0 + float (su),
                                                      s.y0, s.x1 + float (su),
                                                      s.y1, s.r, s.g, s.b,
                                                      s.a, s.w });
                }
            }
        }
    };

    // Land: no culling at all (whole rings, GPU clips). Borders/rivers: a
    // per-segment cull, which is exact.
    append (glGeom.landPoly,   glGeom.coast,      glGeom.coastW,
            true,  true,  false);
    append (glGeom.borderPoly, glGeom.bordersCol, glGeom.bordersW,
            false, false, true);
    append (glGeom.riverPoly,  glGeom.riversCol,  glGeom.riversW,
            false, false, true);

    glCanvas->setCoastFill (fill);
    glCanvas->setStrokes (strokes);
    // The land is not culled, so the buffer covers the whole projection: only
    // a cache rebuild (detail level, colours, features) needs another upload.
    glGeomU0 = -1e30; glGeomV0 = -1e30; glGeomU1 = 1e30; glGeomV1 = 1e30;
    glGeomUploaded = true;
    if (glProfile ())
        qInfo ().nospace () << "  geometry upload: fill verts="
                            << fill.size () / 6
                            << ", stroke segments=" << strokes.size ();
}

//-------------------------------------------------------------------------------
// Places all geometry (coast fill, strokes, grid, isolines) for the view: the
// canvas holds it in projection units and turns these four numbers into a
// screen transform, so a pan only updates them.
//-------------------------------------------------------------------------------
void Terrain::glSetView (Projection *p)
{
    if (glCanvas == nullptr || p == nullptr)
        return;
    double sx = 0, sy = 0;
    p->screenScales (&sx, &sy);
    glCanvas->setGeomView (sx, sy, p->getCX (), p->getCY ());
}

//-------------------------------------------------------------------------------
// Renders the scene for the GL canvas: the meteo raster layer and the
// place-name layer (both view-dependent) plus the view-independent coast
// geometry. Only the raster layers are re-drawn when the view moves; the
// geometry just gets new view uniforms.
//-------------------------------------------------------------------------------
void Terrain::renderLayersGL ()
{
    const int M = int (kGLMargin);
    const int W = width ()  + 2 * M;
    const int H = height () + 2 * M;
    if (W <= 0 || H <= 0 || !drawer)
        return;

    QElapsedTimer tm;
    if (glProfile ()) {
        tm.start ();
        qInfo () << "renderLayersGL" << W << "x" << H;
    }
    auto lap = [&] (const char *what) {
        if (! glProfile ())
            return;
        qInfo ().nospace () << "  " << what << ": "
                            << tm.nsecsElapsed () / 1.0e6 << " ms";
        tm.restart ();
    };

    Projection *p = proj->clone ();
    assert (p);
    // The layer spans the widget plus a margin on every side, i.e. more than
    // 360 degrees of longitude at world zoom. Keep the window centered on the
    // widget view: the normal setScreenSize() would normalize it by -360.
    p->setScreenSizeLayer (W, H);
    lap ("projection clone");

    GshhsReader* gshhs = drawer->getGshhsReader ();
    // The GL path never runs draw_Map_Background/drawSeaBorders, which are
    // what normally pick the coastline detail level for the current zoom.
    // Do it here, against the widget projection (the layer clone has a
    // bigger screen and would select the wrong level).
    if (gshhs != nullptr)
        gshhs->selectQualityFor (proj, /*allowRangs=*/false);
    // Different coastline detail level / colours / visible features: the
    // projection-unit rings no longer describe what should be drawn.
    if (! glGeomKeyMatches ()) {
        glGeom.valid = false;
        glGeomUploaded = false;
    }
    // The RANGS reader draws its own (detailed) base map and its coast
    // outlines; in that mode the strokes must stay on the painter path.
    const bool rangsBase = (gshhs == nullptr || gshhs->usesRangsReader ());

    // Place names and city dots: collected as data and drawn as textured GPU
    // quads from the label atlas, so there is no place-name raster layer to
    // re-render when the view moves (a pan only moves the view uniforms).
    std::vector<MapLabel> mapLabels;
    drawer->collectMapLabels (p, mapLabels);
    lap ("labels (collect)");

    lap ("background layer");

    QImage overMeteo;
    bool meteoRaster = false;      // the painter left something in it
    std::vector<IsoLine*> isolines;
    FieldLayer field;
    bool useFieldShader = false;
    if (!m_loading && currentFileType == DATATYPE_GRIB && griddedPlot) {
        // Scalar colormap fields and regular-grid 2D wind/current speed
        // fields go through the fragment shader (grid + mapping + LUT
        // textures); other multi-record variants (deltas, gusts) stay on the
        // painter path. Wind is the default colormap, so computing its speed
        // grid once and letting the GPU colour it avoids a ~70 ms per-pixel
        // CPU rasterisation (plus texture upload) on every pan out of the
        // cached layer margin.
        const DataCode dtc = drawer->getColorMapData ();
        if (dtc.dataType != GRB_TYPE_NOT_DEFINED) {
            GriddedReader* reader = griddedPlot->getReader ();
            GriddedRecord* rec = nullptr;
            GriddedRecord* recY = nullptr;
            DataCode colorDtc = dtc;
            bool vector2d = false;
            if (griddedPlot->isScalarColorMapField (dtc)) {
                rec = (reader != nullptr)
                        ? reader->getRecord (dtc, griddedPlot->getCurrentDate ())
                        : nullptr;
                if (griddedPlot->isJetStreamColorMap ()
                    && dtc.dataType == GRB_WIND_SPEED)
                    colorDtc.dataType = GRB_PRV_WIND_JET;
            } else if (dtc.dataType == GRB_PRV_WIND_XY2D
                       || dtc.dataType == GRB_PRV_WIND_JET) {
                if (reader != nullptr) {
                    const time_t date = griddedPlot->getCurrentDate ();
                    rec = reader->getRecord (
                            DataCode (GRB_WIND_VX, dtc.levelType,
                                      dtc.levelValue), date);
                    recY = reader->getRecord (
                            DataCode (GRB_WIND_VY, dtc.levelType,
                                      dtc.levelValue), date);
                }
                // Same colour function choice as GribPlot::draw_ColoredMapPlain.
                DataCode windDtc = dtc;
                if (windDtc.dataType == GRB_PRV_WIND_JET)
                    windDtc.dataType = GRB_PRV_WIND_XY2D;
                colorDtc = windDtc;
                if (griddedPlot->isJetStreamColorMap ()
                    && windDtc.dataType == GRB_PRV_WIND_XY2D)
                    colorDtc.dataType = GRB_PRV_WIND_JET;
                vector2d = true;
            } else if (dtc.dataType == GRB_PRV_CUR_XY2D) {
                if (reader != nullptr) {
                    const time_t date = griddedPlot->getCurrentDate ();
                    rec = reader->getRecord (
                            DataCode (GRB_CUR_VX, dtc.levelType,
                                      dtc.levelValue), date);
                    recY = reader->getRecord (
                            DataCode (GRB_CUR_VY, dtc.levelType,
                                      dtc.levelValue), date);
                }
                vector2d = true;
            }
            bool gridOk = rec != nullptr && rec->isRegularGrid ()
                    && rec->getNi () > 0 && rec->getNj () > 0;
            double lon0 = 0, lat0 = 0;
            if (gridOk) {
                rec->getXY (0, 0, &lon0, &lat0);
            }
            if (gridOk && vector2d) {
                double lonY = 0, latY = 0;
                gridOk = recY != nullptr && recY->isRegularGrid ()
                        && recY->getNi () == rec->getNi ()
                        && recY->getNj () == rec->getNj ();
                if (gridOk) {
                    recY->getXY (0, 0, &lonY, &latY);
                    auto sameMetric = [] (double a, double b) {
                        return qAbs (a - b)
                                <= 1e-6 * qMax (1.0, qMax (qAbs (a), qAbs (b)));
                    };
                    gridOk = sameMetric (lonY, lon0)
                            && sameMetric (latY, lat0)
                            && sameMetric (recY->getDeltaX (), rec->getDeltaX ())
                            && sameMetric (recY->getDeltaY (), rec->getDeltaY ());
                }
            }
            if (gridOk) {
                const int ni = rec->getNi ();
                const int nj = rec->getNj ();
                field.ni = ni;
                field.nj = nj;
                field.lon0 = lon0;
                field.lat0 = lat0;
                field.dlon = rec->getDeltaX ();
                field.dlat = rec->getDeltaY ();
                field.values.resize (size_t (ni) * nj);
                double vmin = 1e30, vmax = -1e30;
                for (int j = 0; j < nj; j++) {
                    for (int i = 0; i < ni; i++) {
                        double v = rec->getValueOnRegularGrid (i, j);
                        if (vector2d) {
                            const double vy = recY->getValueOnRegularGrid (i, j);
                            if (GribDataIsDef (v) && GribDataIsDef (vy))
                                v = std::sqrt (v * v + vy * vy);
                            else
                                v = GRIB_NOTDEF;
                        }
                        if (GribDataIsDef (v)) {
                            field.values[size_t (j) * ni + i] = float (v);
                            if (v < vmin) vmin = v;
                            if (v > vmax) vmax = v;
                        } else {
                            field.values[size_t (j) * ni + i] =
                                std::numeric_limits<float>::quiet_NaN ();
                        }
                    }
                }
                if (vmin > vmax) { vmin = 0; vmax = 1; }
                field.vmin = vmin;
                field.vmax = vmax;
                field.lut.resize (256 * 4);
                for (int i = 0; i < 256; i++) {
                    const QRgb c = griddedPlot->colorForValue (
                            colorDtc, vmin + (vmax - vmin) * i / 255.0, true);
                    field.lut[size_t (i) * 4 + 0] = qRed (c) / 255.0;
                    field.lut[size_t (i) * 4 + 1] = qGreen (c) / 255.0;
                    field.lut[size_t (i) * 4 + 2] = qBlue (c) / 255.0;
                    field.lut[size_t (i) * 4 + 3] = qAlpha (c) / 255.0;
                }
                field.mapW = qMax (1, W / 2);
                field.mapH = qMax (1, H / 2);
                // Cylindrical projections: longitude depends only on the
                // column and latitude only on the row, so two 1-D tables are
                // exact - and cost ~1.8k inverse projections instead of the
                // ~750k the 2-D texture needs (18 ms per redraw).
                field.separable = p->isCylindrical ();
                if (field.separable) {
                    field.mapX.resize (size_t (field.mapW));
                    field.mapY.resize (size_t (field.mapH));
                    for (int x = 0; x < field.mapW; x++) {
                        double lon = 0, lat = 0;
                        p->screen2map (x * 2, 0, &lon, &lat);
                        field.mapX[size_t (x)] = float (lon);
                    }
                    for (int y = 0; y < field.mapH; y++) {
                        double lon = 0, lat = 0;
                        p->screen2map (0, y * 2, &lon, &lat);
                        field.mapY[size_t (y)] = float (lat);
                    }
                } else {
                    field.map.resize (size_t (field.mapW) * field.mapH * 2);
                    for (int y = 0; y < field.mapH; y++) {
                        for (int x = 0; x < field.mapW; x++) {
                            double lon = 0, lat = 0;
                            p->screen2map (x * 2, y * 2, &lon, &lat);
                            field.map[size_t (y) * field.mapW * 2
                                      + size_t (x) * 2 + 0] = float (lon);
                            field.map[size_t (y) * field.mapW * 2
                                      + size_t (x) * 2 + 1] = float (lat);
                        }
                    }
                }
                useFieldShader = true;
            }
        }
        lap ("scalar field layer");
        {
            // The painter layer is only needed when it will actually draw a
            // raster: the scalar field shader owns the colormap, vectors and
            // isolines are GL geometry, and the remaining painter outputs are
            // the optional labels/min-max/grid overlays. Skipping the
            // full-size ARGB image (and its memset) in the common scalar-field
            // case saves a few milliseconds per rebuild during pans.
            const bool painterMayRaster = ! useFieldShader
                    || (drawer->showIsobars && drawer->showIsobarsLabels)
                    || (drawer->showIsotherms0 && drawer->showIsotherms0Labels)
                    || (drawer->showGeopotential && drawer->showGeopotentialLabels)
                    || (drawer->showIsotherms && drawer->showIsotherms_Labels)
                    || (drawer->showLinesThetaE && drawer->showLinesThetaE_Labels)
                    || drawer->showPressureMinMax
                    || drawer->showTemperatureLabels
                    || drawer->showGribGrid;
            if (painterMayRaster) {
                overMeteo = QImage (W, H, QImage::Format_ARGB32_Premultiplied);
                overMeteo.fill (qRgba (0, 0, 0, 0));
            } else {
                // Valid painter target at a trivial size: the call below
                // still sets pens/runs the isoline pass even though it emits
                // no painter output.
                overMeteo = QImage (1, 1, QImage::Format_ARGB32_Premultiplied);
                overMeteo.fill (qRgba (0, 0, 0, 0));
            }
            QPainter po (&overMeteo);
            po.setRenderHint (QPainter::Antialiasing, true);
            // Isolines are drawn as GL geometry, not painter strokes: collect
            // the marching-squares segments (ownership moves to us). The
            // arrows/covered zone are GL geometry too (collectMeteoVectors
            // below); the painter only keeps the colormap fills and labels,
            // and reports whether it drew anything (meteoRaster).
            drawer->draw_MeteoData_Gridded (po, p, griddedPlot, &isolines,
                                            true, useFieldShader, false,
                                            false, true, &meteoRaster);
            if (! painterMayRaster)
                meteoRaster = false;
        }
        lap ("meteo layer (painter)");
    }

    // Meteo vectors as instanced GL geometry (covered zone + arrows), in
    // projection units: re-emitted per view change, never per pan.
    std::vector<LineInstance> metSegs;
    std::vector<float> metFill;
    drawer->collectMeteoVectors (p, griddedPlot, metSegs, metFill);

    // Isoline segments in projection units (so they move with the map on a
    // pan); off-screen ones are dropped, as before.
    std::vector<LineInstance> isolSegs;
    for (IsoLine* iso : isolines) {
        const QColor col = iso->isoColor ();
        const uint8_t cr = uint8_t (col.red ()), cg = uint8_t (col.green ());
        const uint8_t cb = uint8_t (col.blue ()), ca = uint8_t (col.alpha ());
        for (Segment* s : iso->segments ()) {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            proj->map2screen (s->px1, s->py1, &x0, &y0);
            proj->map2screen (s->px2, s->py2, &x1, &y1);
            if (qMax (x0, x1) < 0 || qMin (x0, x1) > W
                || qMax (y0, y1) < 0 || qMin (y0, y1) > H)
                continue;
            double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
            proj->projUnits (s->px1, s->py1, &u0, &v0);
            proj->projUnits (s->px2, s->py2, &u1, &v1);
            isolSegs.push_back (LineInstance { float (u0), float (v0),
                                               float (u1), float (v1),
                                               cr, cg, cb, ca,
                                               float (qMax (0.5, iso->isoWidth ())) });
        }
    }
    qDeleteAll (isolines);
    lap ("isolines -> geometry");

    // Labels as textured quads (atlas entries are added on demand; the atlas
    // texture itself is only re-uploaded when a new string showed up).
    std::vector<LabelInstance> labelInsts;
    labelInsts.reserve (mapLabels.size ());
    for (const MapLabel& lbl : mapLabels) {
        QRect px;
        if (! labelAtlasEntry (lbl, &px))
            continue;
        double u = 0, v = 0;
        proj->projUnits (lbl.lon, lbl.lat, &u, &v);
        const double aw = labelAtlas.image.width ();
        const double ah = labelAtlas.image.height ();
        LabelInstance li;
        li.u = float (u);
        li.v = float (v);
        li.dx = float (lbl.dx);
        li.dy = float (lbl.dy);
        li.w = float (px.width ());
        li.h = float (px.height ());
        li.u0 = float (px.x () / aw);
        li.v0 = float (px.y () / ah);
        li.u1 = float ((px.x () + px.width ()) / aw);
        li.v1 = float ((px.y () + px.height ()) / ah);
        li.r = uint8_t (lbl.color.red ());
        li.g = uint8_t (lbl.color.green ());
        li.b = uint8_t (lbl.color.blue ());
        li.a = uint8_t (lbl.color.alpha ());
        labelInsts.push_back (li);
    }
    lap ("labels -> quads");

    if (glCanvas) {
        MapGLCanvas::Scene scene;
        scene.meteo = meteoRaster ? overMeteo : QImage ();
        scene.uploadMeteo = meteoRaster;
        scene.margin = M;
        scene.w = W;
        scene.h = H;
        if (! scene.meteo.isNull ())
            scene.uploadMeteo = true;

        // One context bind for the whole batch: individual makeCurrent() /
        // doneCurrent() calls per buffer cost milliseconds each.
        glCanvas->beginUpload ();
        glCanvas->setSeaColor (drawer->getSeaColor ());
        glCanvas->setScene (scene);
        lap ("upload: scene textures");
        glSetView (proj);
        glCanvas->setIsolines (isolSegs);
        glCanvas->setField (useFieldShader ? field : FieldLayer ());
        glCanvas->setMeteoVectors (metSegs);
        glCanvas->setMeteoFill (metFill);
        lap ("upload: isolines + field + meteo vectors");
        uploadGLGeometry (proj, !glGeomUploaded);
        lap ("upload: geometry vbo");
        if (labelAtlas.dirty) {
            glCanvas->setLabelAtlas (labelAtlas.image);
            labelAtlas.dirty = false;
        }
        glCanvas->setLabels (labelInsts);
        // The lon/lat grid depends on the visible area, so it is rebuilt (and
        // re-uploaded) with the view; it is a few dozen segments. The toggle
        // must be honoured here too: the raster painter checks the same flag.
        std::vector<LineInstance> gridSegs;
        if (drawer->showLonLatGrid) {
            LonLatGrid grid;
            grid.segments (proj, gridSegs);
        }
        glCanvas->setGrid (gridSegs);
        glCanvas->endUpload ();
        lap ("upload: grid");
    }
    lap ("upload (textures + VBOs)");
    delete p;
}//---------------------------------------------------------
// Map scene with load-state guards: during a file load (or without a
// plotter) only the background/coast is drawn, never the meteo layer or
// cartouche built from a half-initialized plotter.
//---------------------------------------------------------
void Terrain::drawMapScene (QPainter& pnt, bool mustRedraw, bool isEarthMapValid)
{
    if (m_loading || griddedPlot == nullptr
        || currentFileType != DATATYPE_GRIB) {
        drawer->draw_GSHHS (pnt, mustRedraw, isEarthMapValid, proj);
        return;
    }
    drawer->draw_GSHHS_and_GriddedData (pnt, mustRedraw, isEarthMapValid, proj,
                                        griddedPlot, drawCartouche);
}

//---------------------------------------------------------
// paintEvent
//---------------------------------------------------------
void Terrain::paintEvent(QPaintEvent *)
{
    // Nested paint events (progress dialogs spin event loops) must not
    // re-enter painting: with a half-loaded plotter that crashed on real
    // hardware (null plotter in the cartouche, stack exhaustion).
    if (m_painting)
        return;
    struct PaintGuard { bool& f; ~PaintGuard () { f = false; } } pg{m_painting};
    m_painting = true;

    if (glMode) {
        // The GL canvas owns the scene; rebuild the cached layers only when
        // something actually changed. Selection/route live in the overlay.
        if (mustRedraw || !glCanvas->hasScene ()) {
            renderLayersGL ();
            delete lastGLProj;
            lastGLProj = proj->clone ();
            glShiftX = glShiftY = 0.0;
            mustRedraw = false;
            isEarthMapValid = true;
            pleaseWait = false;
            if (!glWatchdogArmed) {
                // If the GL canvas never paints (broken driver / platform),
                // fall back to the raster path instead of showing a blank map.
                glWatchdogArmed = true;
                glWatchdog = new QTimer (this);
                glWatchdog->setSingleShot (true);
                connect (glWatchdog, &QTimer::timeout, this, [this] () {
                    // A scene was requested, but the canvas never managed to
                    // put a frame on screen (no context, shader failure, dead
                    // driver): fall back to the raster painter.
                    if (glCanvas && glCanvas->sceneRequested ()
                        && !glCanvas->hasPainted ()) {
                        qWarning () << "MapGLCanvas never painted; "
                                       "falling back to the raster renderer.";
                        // Also persists mapUseOpenGL=false so the next start
                        // goes straight to software rendering.
                        setUseOpenGL (false);
                    }
                });
                glWatchdog->start (2500);
            }
        }
        return;
    }

    QPainter pnt (this);
    if (!isResizing || !firstDrawingIsDone)
    {
        firstDrawingIsDone = true;
        // Draw the map and the GRIB data
        QCursor oldcursor = cursor();
        setCursor(Qt::WaitCursor);
        
        drawMapScene (pnt, mustRedraw, isEarthMapValid);
        
        setCursor(oldcursor);
        isEarthMapValid = true;
        mustRedraw = false;
        pleaseWait = false;
    }
    else {
        drawMapScene (pnt, false, true);
    }
    // In raster mode the map scene still carries the cartouche; draw the
    // selection/crop rectangle and the other overlays on top of it.
    drawOverlay (pnt, false);
}
//------------------------------------------------------------------
time_t Terrain::getCurrentDate()
{
    switch (currentFileType) {
        case DATATYPE_GRIB :
            if (griddedPlot && griddedPlot->isReaderOk() )
                return griddedPlot->getCurrentDate();
            break;
        default :
            return 0;
    }
    return 0;
}
//------------------------------------------------------------------------
QPixmap * Terrain::createPixmap (time_t date, int width, int height)
{
    Projection *scaledproj = proj->clone(); 
    MapDrawer  *scaleddrawer = new MapDrawer (*drawer);
    QPixmap *pixmap = nullptr;
    
    if (scaledproj && scaleddrawer)
    {
        double x0,y0, x1,y1;
        scaledproj->getVisibleArea (&x0,&y0, &x1,&y1);
        scaledproj->setScreenSize  (width, height);
        scaledproj->setVisibleArea (x0,y0, x1,y1);
        switch (currentFileType) {
            case DATATYPE_GRIB :
                if (griddedPlot && griddedPlot->isReaderOk() )
                {
                    pixmap = scaleddrawer->createPixmap_GriddedData ( 
                                        date, 
                                        false, 
                                        griddedPlot, 
                                        scaledproj, 
                                        getListPOIs() );
                }
                break;
            default :	// draw only map
                pixmap = scaleddrawer->createPixmap_GriddedData ( 
                                    date, 
                                    false, 
                                    nullptr,
                                    scaledproj, 
                                    getListPOIs() );
        }
    }
    else {
        DBG("Memory problem... ");
    }
    delete scaledproj;
    delete scaleddrawer;
    return pixmap;
}

//---------------------------------------------------------
void Terrain::slot_Zoom_In()
{
    proj->zoom(1.3);
    setProjection(proj);
}
void Terrain::slot_Zoom_Out()
{
    proj->zoom(0.7);
    setProjection(proj);
}
//---------------------------------------------------------
void Terrain::slot_Zoom_Sel()
{
    double x0, y0, x1, y1;
    if (getSelectedRectangle(&x0,&y0, &x1,&y1))
    {
        // zoom sur la zone sélectionnée
        proj->setVisibleArea(x0,y0, x1,y1);
        isSelectionZoneEnCours = false;
        selX0 = selY0 = 0;
        selX1 = selY1 = 0;
    }
    else {
        indicateWaitingMap();
        selX0 = selY0 = 0;
        selX1 = selY1 = 0;
        isSelectionZoneEnCours = false;
        isEarthMapValid = false;
        mustRedraw = true;
        zoomOnFileZone();
        update();
    }
    setProjection(proj);
}
//---------------------------------------------------------
void Terrain::slot_Zoom_All()
{
    proj->setVisibleAreaEarth();
    setProjection(proj);
}
//------------------------------------------------
void Terrain::slot_Go_Left()
{
    proj->move( 0.25, 0);
    setProjection(proj);
}
void Terrain::slot_Go_Right()
{
    proj->move(-0.25, 0);
    setProjection(proj);
}
void Terrain::slot_Go_Up()
{
    proj->move(0,  -0.25);
    setProjection(proj);
}
void Terrain::slot_Go_Down()
{
    proj->move(0,  0.25);
    setProjection(proj);
}

//---------------------------------------------------------
void Terrain::setShowPOIs(bool show)
{
    Util::setSetting("showPOIs", show);
    // list of all the POI's
    QList<POI*> lpois = getListPOIs();
    for (auto lpoi : lpois)
    {
        if (show)
            lpoi->setVisible(true);
        else
            lpoi->setVisible(false);
    }
}

//-------------------------------------------------------
void Terrain::setGeopotentialData (const DataCode &dtc)
{
//	griddedPlot->getReader()->hasData (dtc);
    if (drawer->getGeopotentialData() != dtc) {
        Util::setSetting ("geopotentialLinesData", DataCodeStr::serialize(dtc));
        drawer->setGeopotentialData (dtc);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawGeopotential (bool b)
{
    if (drawer->showGeopotential != b) {
        drawer->showGeopotential = b;
        Util::setSetting ("drawGeopotentialLines", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawGeopotentialLabels (bool b)
{
    if (drawer->showGeopotentialLabels != b) {
        drawer->showGeopotentialLabels = b;
        Util::setSetting ("drawGeopotentialLinesLabels", b);
        mustRedraw = true;
        update(); 
    }
}
//-------------------------------------------------------
void Terrain::setGeopotentialStep (int step)
{
    if (drawer->geopotentialStep != step)  {
        drawer->geopotentialStep = step;
        Util::setSetting ("drawGeopotentialLinesStep", step);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
DataCode Terrain::getColorMapData ()
{ 
    DataCode dtc = drawer->getColorMapData();
    if (dtc.dataType == GRB_PRV_WIND_XY2D) {
        if (Util::getSetting("useJetStreamColorMap", false).toBool()) {
            dtc.dataType = GRB_PRV_WIND_JET;
        }
    }
    return dtc; 
}

