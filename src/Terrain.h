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

#ifndef TERRAIN_H
#define TERRAIN_H
#include <memory>

#include <QWidget>
#include <QToolBar>
#include <QBitmap>
#include <QTimer>
#include <QPen>
#include <QHash>
#include <QFont>

#include "GshhsReader.h"
#include "GisReader.h"
#include "Projection.h"
#include "POI.h"

#include "MapDrawer.h"
#include "GribPlot.h"
#include "LongTaskProgress.h"
#include "LineGeometry.h"

#include <vector>


//==============================================================================
class Terrain : public QWidget
{
    Q_OBJECT

public:
    Terrain (QWidget *parent, Projection *proj, std::shared_ptr<GshhsReader> gshhsReader);
    ~Terrain ();

    void    setCurrentDate (time_t t);
    time_t  getCurrentDate ();
    
    MapDrawer   *getDrawer()      {return drawer;}
    Projection  *getProjection()  {return proj;}
    bool         isUsingOpenGL() const {return glMode;}
    
    FileDataType  loadMeteoDataFile (const QString& fileName, bool zoom);
    FileDataType  getMeteoFileType()  {return currentFileType;}

    void  closeMeteoDataFile();

    //--------------------------------------------------------
    GriddedPlotter  *getGriddedPlotter ();
    //--------------------------------------------------------
    
    void  indicateWaitingMap();    // Affiche un message d'attente
    // Force a full scene rebuild (e.g. after installing extra map data).
    void  forceRedraw () {mustRedraw = true; update ();}
    
    bool  isSelectingZone()      {return isSelectionZoneEnCours;}
    bool  isDraggingMap() const  {return isDraggingMapEnCours;}
    
    void  getLastMousePosition (int *x, int *y) { *x = lastMouseX;
                                                  *y = lastMouseY; }

    void  setMouseLeftSelect(bool isSelect);
    
    void  zoomOnZone      (double x0, double y0, double x1, double y1);
    void  setSpecialZone  (double x0, double y0, double x1, double y1);
    void  showSpecialZone (bool b);
    
    
    bool  getSelectedRectangle (double *x0, double *y0, double *x1, double *y1);
    bool  getSelectedLine      (double *x0, double *y0, double *x1, double *y1);
    bool  getGribFileRectangle (double *x0, double *y0, double *x1, double *y1);
    
    QList<POI*> getListPOIs() { return findChildren <POI*>(); }
    
    void     setColorMapData (const DataCode &dtc);
    DataCode getColorMapData ();
                    
    QPixmap * createPixmap (time_t date, int width, int height);
    
public slots :
    // Map
    void setProjection (Projection *);
    void setDrawRivers (bool);
    void setDrawLonLatGrid (bool);
    void setDrawCountriesBorders (bool);
    void setDrawOrthodromie (bool);
    void setCountriesNames  (bool);
    void slotTemperatureLabels (bool);
    void setMapQuality (int q);
    
    void slot_Zoom_In  ();
    void slot_Zoom_Out ();
    void slot_Zoom_Sel ();
    void slot_Zoom_All ();
    void slot_Go_Left  ();
    void slot_Go_Right ();
    void slot_Go_Up   ();
    void slot_Go_Down ();
    
    void setShowPOIs (bool);
    void updateGraphicsParameters ();
    
    void setUseOpenGL (bool);   // Options menu: GPU canvas vs software raster

    void setColorMapSmooth 	  (bool);
    void setInterpolateMissingRecords(bool);
    void setDuplicateFirstCumulativeRecord 	  (bool);
    void setDuplicateMissingWaveRecords 	  (bool);
    void setInterpolateValues 	  (bool);
    void setWindArrowsOnGribGrid  (bool);
    void setDrawWindArrows    (bool);
    void setCurrentArrowsOnGribGrid  (bool);
    void setDrawCurrentArrows    (bool);
    void setBarbules          (bool);
    void setThinArrows        (bool);

    void setGribGrid          (bool);
    void setCitiesNamesLevel  (int level);
    void setWaveArrowsType    (int type);
    
    void setDrawIsobars       (bool);
    void setDrawIsobarsLabels (bool);    
    void setIsobarsStep		  (double step);
    void setPressureMinMax    (bool);

    void setGeopotentialData	   (const DataCode &dtc);
    void setDrawGeopotential       (bool);
    void setDrawGeopotentialLabels (bool);    
    void setGeopotentialStep       (int);    
    
    void setDrawIsotherms0       (bool);
    void setDrawIsotherms0Labels (bool);
    void setIsotherms0Step	     (double step);
    
    void setDrawIsotherms       (bool);
    void setDrawIsotherms_Labels (bool);
    void setIsotherms_Step	      (double step);
    void setIsotherms_Altitude   (Altitude alt);
    
    void setDrawLinesThetaE       (bool);
    void setDrawLinesThetaE_Labels (bool);
    void setLinesThetaE_Step	    (double step);
    void setLinesThetaE_Altitude   (Altitude alt);
    
    void slotTimerResize();
    void slotTimerZoomWheel();
    void slotMustRedraw();
    
signals:
    void selectionOK  (double x0, double y0, double x1, double y1);
    void mouseClicked (QMouseEvent * e);
    void mouseMoved   (QMouseEvent * e);
    void mouseLeave   (QEvent * e);
    void mapRendererChanged (bool useOpenGL);   // GL on/off (also on fallback)


private:
    MapDrawer *drawer;
    FileDataType  currentFileType;
    bool        m_loading = false;   // file load in progress: paints skip the meteo layer
    bool        m_painting = false;  // paint re-entrancy guard
    void        drawMapScene (QPainter& pnt, bool mustRedraw, bool isEarthMapValid);

    //-----------------------------------------------
    Projection  *proj;
    GisReader   *gisReader;

    GriddedPlotter  *griddedPlot;
    
    bool        isEarthMapValid;
    bool        mustRedraw;

    // GPU canvas mode: a QOpenGLWidget composites cached scene layers
    // through a shader program; panning re-samples them on the GPU.
    // Falls back to the classic raster paintEvent without a GL context.
    bool        glMode;
    class MapGLCanvas  *glCanvas;
    class SelectOverlay *selOverlay;
    class Projection *lastGLProj;      // clone of the projection layers were rendered with
    double      glShiftX, glShiftY;   // pending pan offset in pixels (GL mode)
    int         zoomAnchorX = -1;     // cursor position of the last wheel zoom
    int         zoomAnchorY = -1;
    QTimer     *glWatchdog = nullptr;
    bool        glWatchdogArmed = false;

    // Coast/border/river geometry, in projection units (Projection::projUnits),
    // i.e. in a space that does not depend on the view centre or scale. Built
    // once per (projection, coastline detail level, display settings) and
    // placed by shader uniforms, so panning and zooming never re-project it.
    //
    // Rings are kept per polygon in projection units, with their fill
    // tessellated and their strokes built once per cache. Nothing is culled
    // for the land: the whole ring set is uploaded and the GPU clips it, so a
    // zoom can never leave a piece of coast out (clipping the rings to the
    // view and ear-clipping the result produced holes at high zoom, because a
    // convex clip of a ring that leaves and re-enters the view cuts straight
    // across it).
    struct GLGeomPoly {
        GshhsPolygon* src = nullptr;          // source ring (lon/lat)
        QColor        fillCol;                // fill colour (level dependent)
        bool   built = false;                 // ring projected into proj units
        double umin = 0, vmin = 0, umax = 0, vmax = 0;
        std::vector<float> ring;              // u,v pairs (2 per point)
        bool   fillDone = false;
        std::vector<float> fill;              // u,v,r,g,b,a per vertex
        bool   strokeDone = false;
        std::vector<LineInstance> stroke;     // proj units
    };
    struct GLGeomCache {
        bool     valid = false;
        QByteArray key;                       // Projection::projKey()
        int      quality = -1;
        bool     borders = false, rivers = false;
        QColor   sea, land, coast;
        QColor   bordersCol, riversCol;
        float    coastW = 2.0f, bordersW = 2.0f, riversW = 2.0f;
        // Longitude wrap of the projection space: u(lon+360)-u(lon), 0 when
        // the projection does not wrap (each polygon then exists once).
        double   period = 0.0;
        std::vector<GLGeomPoly> landPoly;     // GSHHS levels 1..4
        std::vector<GLGeomPoly> borderPoly, riverPoly;
    } glGeom;
    // Place names are not a raster layer any more: every string is
    // rasterized once into an atlas (white on transparent) and drawn as a
    // textured quad anchored in projection units, so panning only moves the
    // view uniforms.
    struct LabelAtlas {
        QImage image;
        QHash<QString, QRect> entries;
        int  penX = 1, penY = 1, rowH = 0;
        bool dirty = true;
        void  reset ();
        QRect add (const QString& key, const QString& text,
                   const QFont& font, bool dot = false);
    } labelAtlas;
    bool        labelAtlasEntry (const MapLabel& lbl, QRect *px);
    bool        glGeomUploaded = false;   // canvas holds the GSHHS geometry
    // Projection-space rect of the geometry currently on the GPU (with the
    // upload pad baked in): a view that stays inside it needs no re-upload.
    double      glGeomU0 = 0, glGeomV0 = 0, glGeomU1 = 0, glGeomV1 = 0;
    void        invalidateGLCaches ()
                {glGeom.valid = false; glGeomUploaded = false;}
    bool        glGeomKeyMatches () const;
    void        buildGLGeometry ();
    void        uploadGLGeometry (Projection *view, bool full);
    void        glSetView (Projection *p);

    void        createGLCanvas ();
    void        renderLayersGL ();
    void        drawOverlay (QPainter &pnt, bool withCartouche = true);
    bool    	isResizing;
    bool    	firstDrawingIsDone;
    int 		lastMouseX, lastMouseY;
    
    LongTaskProgress *taskProgress;

    QTimer      *timerResize;
    QTimer      *timerZoomWheel;
    QCursor		myCrossCursor;
    QCursor     enterCursor;

    QCursor     primaryCursor;
    QCursor     primaryCursorClick;
    QCursor     controlCursor;
    QCursor     controlCursorClick;
    QCursor     shiftCursor;
    QCursor     shiftCursorClick;

    double 		deltaZoomWheel;
        
    void  draw_OrthodromieSegment
            (QPainter &pnt, double x0,double y0, double x1,double y1, int recurs=0);
    
    //-----------------------------------------------
    void  paintEvent(QPaintEvent *e);
    void  resizeEvent (QResizeEvent *e);
    
    void  keyPressEvent (QKeyEvent *e);
    void  keyReleaseEvent (QKeyEvent *e);
    
    void  mousePressEvent (QMouseEvent * e);
    void  mouseReleaseEvent (QMouseEvent * e);
    void  mouseMoveEvent (QMouseEvent * e);
    void  enterEvent (QEvent * e);
    void  leaveEvent (QEvent * e);
    void  wheelEvent(QWheelEvent * e) ;
    void  zoomOnFileZone();


    //-----------------------------------------------
    bool     isMouseLeftSelect; // true -> mouseleft=select, mouseleft+control=pan, false -> mouseleft=pan, mouselef+control=select
    bool     isSelectionZoneEnCours;
    bool     isDraggingMapEnCours;
    double   selX0, selY0, selX1, selY1;   // sélection de zone (repère carte)
    double   globalX0, globalY0;		// global position of the mouse
    double   specialZoneX0, specialZoneY0, specialZoneX1, specialZoneY1;   // special zone
    bool     mustShowSpecialZone;
    
    QColor  selectColor;
    Qt::KeyboardModifiers keyModifiers;

    int     quality;
    
    //-----------------------------------------------
    // Flags indiquant les éléments à dessiner
    //-----------------------------------------------
    bool  showOrthodromie;
    bool  interpolateMissingRecords;
    bool  duplicateFirstCumulativeRecord;
    bool  duplicateMissingWaveRecords;
    bool  interpolateValues;
    bool  windArrowsOnGribGrid;
    bool  currentArrowsOnGribGrid;
    bool  drawCartouche;
    
    //-----------------------------------------------
    void  draw_Orthodromie(QPainter &painter);
    void createCrossCursor ();
    bool pleaseWait;     // long task in progress

};

#endif
