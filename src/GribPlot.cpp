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

#include "GribPlot.h"
#include <QMessageBox>
#include <QObject>

#include "Font.h"

//----------------------------------------------------
GribPlot::GribPlot()
{
    initNewGribPlot();
}
//----------------------------------------------------
GribPlot::GribPlot (const GribPlot &model)
    : RegularGridPlot ()
{
    initNewGribPlot (model.mustInterpolateValues, model.drawWindArrowsOnGrid, model.drawCurrentArrowsOnGrid);	
    GribPlot::loadFile (model.fileName);
    GribPlot::interpolateMissingRecords (model.mustInterpolateMissingRecords);
    GribPlot::duplicateFirstCumulativeRecord (model.mustDuplicateFirstCumulativeRecord);
    GribPlot::duplicateMissingWaveRecords (model.mustDuplicateMissingWaveRecords);
}
//----------------------------------------------------
GribPlot::~GribPlot() {
    delete gribReader;
}
//----------------------------------------------------
void GribPlot::initNewGribPlot(bool interpolateValues, bool windArrowsOnGribGrid, bool currentArrowsOnGribGrid)
{
    gribReader = nullptr;
    
    this->mustInterpolateValues = interpolateValues;
    this->drawWindArrowsOnGrid = windArrowsOnGribGrid;
    this->drawCurrentArrowsOnGrid = currentArrowsOnGribGrid;
}
//----------------------------------------------------
void GribPlot::loadGrib (LongTaskProgress * taskProgress, int nbrecs)
{
    listDates.clear();
    
    if (taskProgress != nullptr) 
    {
        QObject::connect(gribReader, &LongTaskMessage::valueChanged,
                taskProgress, &LongTaskProgress::setValue);

        QObject::connect(gribReader, &LongTaskMessage::newMessage,
                taskProgress, &LongTaskProgress::setMessage);

        QObject::connect(taskProgress,   &LongTaskProgress::canceled,
                gribReader, &LongTaskMessage::cancel);
    }
    gribReader->openFile (fileName, nbrecs);
    if (gribReader->isOk())
    {
        listDates = gribReader->getListDates();
        setCurrentDate ( !listDates.empty() ? *(listDates.begin()) : 0);
    }
}
//----------------------------------------------------
void GribPlot::loadFile (const QString &fileName, LongTaskProgress * taskProgress, int nbrecs)
{
    this->fileName = fileName;
    delete gribReader;
    gribReader = new GribReader ();
    loadGrib(taskProgress, nbrecs);
    if (isReaderOk())
        return;
}

//----------------------------------------------------
void GribPlot::duplicateFirstCumulativeRecord ( bool mustDuplicate )
{
    mustDuplicateFirstCumulativeRecord = mustDuplicate;
    if (isReaderOk())
    {
        if (mustDuplicate) {
            gribReader->copyFirstCumulativeRecord ();
        }
        else {
            gribReader->removeFirstCumulativeRecord ();
        }
    }
}

//----------------------------------------------------
void GribPlot::duplicateMissingWaveRecords ( bool mustDuplicate )
{
    mustDuplicateMissingWaveRecords = mustDuplicate;
    if (isReaderOk())
    {
        if (mustDuplicate) {
            gribReader->copyMissingWaveRecords ();
        }
        else {
            gribReader->removeMissingWaveRecords ();
        }
    }
}

//----------------------------------------------------
void GribPlot::interpolateMissingRecords ( bool mustInterpolate )
{
    mustInterpolateMissingRecords = mustInterpolate;
    if (isReaderOk())
    {
        if (mustInterpolate) {
            gribReader->interpolateMissingRecords ();
        }
        else {
            gribReader->removeInterpolateRecords ();
        }
    }
}

//----------------------------------------------------
void GribPlot::setCurrentDate (time_t t)
{
    currentDate = t;
}
 

//-------------------------------------------------------------
// Grille GRIB
void GribPlot::draw_GridPoints (const DataCode &dtc, QPainter &pnt, const Projection *proj)
{
    if (!isReaderOk()) {
        return;
    }
//     GribRecord *rec = gribReader->getFirstGribRecord ();
    DataCode dd;
    int type = gribReader->getDataTypeAlias(dtc.dataType);

    dd = DataCode (type, dtc.levelType, dtc.levelValue);
        
    GribRecord *rec = gribReader->getRecord (dd, getCurrentDate());
    if (! rec)
        return;

    const int dl=2;
    if (! analyseVisibleGridDensity(proj, rec, dl*4)) {
        // XXX display a warning
        return;
    }

    int deltaI, deltaJ;
    analyseVisibleGridDensity (proj, rec, 6, &deltaI, &deltaJ);
    for (int j=0; j<rec->getNj(); j+=deltaJ) {
        for (int i=0; i<rec->getNi(); i+=deltaI) {
            if (rec->hasValue(i,j))
            {
                double lon, lat;
                int px,py;
                rec->getXY(i, j, &lon , &lat);
                proj->map2screen(lon, lat, &px,&py);
                pnt.drawLine(px-dl,py, px+dl,py);
                pnt.drawLine(px,py-dl, px,py+dl);
                proj->map2screen(lon -360.0, lat, &px,&py);
                pnt.drawLine(px-dl,py, px+dl,py);
                pnt.drawLine(px,py-dl, px,py+dl);
            }
        }
    }
}


//==================================================================================
// Flèches de direction du vent
//==================================================================================
void GribPlot::draw_WIND_Arrows (
                Altitude altitude, 
                bool barbules, QColor arrowsColor, 
                QPainter &pnt, const Projection *proj )
{
    if (!isReaderOk()) {
        return;
    }
    windAltitude = altitude;
    windArrowColor = arrowsColor;
    GribRecord *recx = gribReader->getRecord
                                (DataCode(GRB_WIND_VX,altitude),currentDate);
    GribRecord *recy = gribReader->getRecord 
                                (DataCode(GRB_WIND_VY,altitude),currentDate);

    bool polar = false;
    if (recx == nullptr || recy == nullptr) {
        polar = true;
        recx = gribReader->getRecord
                                (DataCode(GRB_WIND_SPEED,altitude),currentDate);
        recy = gribReader->getRecord 
                                (DataCode(GRB_WIND_DIR,altitude),currentDate);
    }

    if (recx == nullptr || recy == nullptr)
        return;        
    
    int i, j;
    double lon, lat;

    auto draw_wind_arrow = [&] {
        if (recx->isPointInMap(lon, lat)) {
            double vx = recx->getInterpolatedValue(lon, lat, mustInterpolateValues);
            double vy = recy->getInterpolatedValue(lon, lat, mustInterpolateValues);
            if (GribDataIsDef(vx) && GribDataIsDef(vy)) {
                if (polar) {
                    // vx speed, vy angle
                    double ang = vy/180.0*M_PI;
                    double si=vx*sin(ang),  co=vx*cos(ang);
                    vx = -si;
                    vy = -co;
                }
                if (barbules)
                    drawWindArrowWithBarbs(pnt, i,j, vx,vy, (lat<0), arrowsColor);
                else
                    drawWindArrow(pnt, i,j, vx,vy);
            }
        }
    };

    int space;
    if (barbules)
        space =  drawWindArrowsOnGrid ? windBarbuleSpaceOnGrid : windBarbuleSpace;
    else
        space =  drawWindArrowsOnGrid ? windArrowSpaceOnGrid : windArrowSpace;

    bool draw_on_grid = drawWindArrowsOnGrid;
    if (draw_on_grid && ! analyseVisibleGridDensity(proj, recx, space/2)) {
        draw_on_grid = false;
        space =  barbules ? windBarbuleSpace:windArrowSpace;
    }
    
    int W = proj->getW();
    int H = proj->getH();
    if (draw_on_grid)
    {	// Flèches uniquement sur les points de la grille
        for (int gj=0; gj<recx->getNj(); gj++) {
            for (int gi=0; gi<recx->getNi(); gi++) {
                recx->getXY(gi, gj, &lon, &lat);
                if (! recx->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                proj->map2screen(lon, lat, &i,&j);
                if (i > W)
                    proj->map2screen(lon-360, lat, &i,&j);

                draw_wind_arrow();
            }
        }
    }
    else
    {	// Flèches uniformément réparties sur l'écran
        for (j= 0; j<H; j+=space) {
            for (i= 0; i< W; i+=space) {
                proj->screen2map(i,j, &lon,&lat);
                if (! recx->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                draw_wind_arrow();
            }
        }
    }
}


//==================================================================================
// Flèches de direction du current
//==================================================================================
void GribPlot::draw_CURRENT_Arrows (
                Altitude altitude, 
                QColor arrowsColor, 
                QPainter &pnt, const Projection *proj )
{
    if (!isReaderOk()) {
        return;
    }
    currentAltitude = altitude;
    currentArrowColor = arrowsColor;

    GribRecord *recx = gribReader->getRecord
                                (DataCode(GRB_CUR_VX,altitude),currentDate);
    GribRecord *recy = gribReader->getRecord 
                                (DataCode(GRB_CUR_VY,altitude),currentDate);
    bool polar = false;
    if (recx == nullptr || recy == nullptr) {
        polar = true;
        recx = gribReader->getRecord
                                (DataCode(GRB_CUR_SPEED,altitude),currentDate);
        recy = gribReader->getRecord 
                                (DataCode(GRB_CUR_DIR,altitude),currentDate);
    }

    if (recx == nullptr || recy == nullptr)
        return;        

    int i, j;
    double lon, lat;

    bool draw_on_grid = drawCurrentArrowsOnGrid;
    if (draw_on_grid && ! analyseVisibleGridDensity(proj, recx, currentArrowSpaceOnGrid/2)) {
        draw_on_grid = false;
    }

    auto draw_current_arrow = [&] {
        if (recx->isPointInMap(lon, lat)) {
            double vx = recx->getInterpolatedValue(lon, lat, mustInterpolateValues);
            double vy = recy->getInterpolatedValue(lon, lat, mustInterpolateValues);
            if (GribDataIsDef(vx) && GribDataIsDef(vy)) {
                if (polar) {
                    double ang = vy/180.0*M_PI;
                    double si=vx*sin(ang),  co=vx*cos(ang);
                    vx = -si;
                    vy = -co;
                }
                drawCurrentArrow(pnt, i,j, vx,vy);
            }
        }
    };

    int W = proj->getW();
    int H = proj->getH();
    if (draw_on_grid)
    {	// Flèches uniquement sur les points de la grille
        for (int gj=0; gj<recx->getNj(); gj++) {
            for (int gi=0; gi<recx->getNi(); gi++) {
                recx->getXY(gi, gj, &lon, &lat);
                if (! recx->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                proj->map2screen(lon,lat, &i,&j);
                if (i > W)
                    proj->map2screen(lon-360, lat, &i,&j);

                draw_current_arrow();
            }
        }
    }
    else 
    {	// Flèches uniformément réparties sur l'écran
        int space = currentArrowSpace;
        for (j=0; j<H; j+=space) {
            for (i=0; i<W; i+=space) {
                proj->screen2map(i,j, &lon, &lat);
                if (! recx->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                draw_current_arrow();
            }
        }
    }
}

//--------------------------------------------------------------------------
void GribPlot::draw_ColoredMapPlain (
                        DataCode dtc,
                        bool smooth,
                        QPainter &pnt, 
                        const Projection *proj)
{
    if (!isReaderOk())
        return;

    if (dtc.dataType == GRB_PRV_WIND_JET) {
        dtc.dataType = GRB_PRV_WIND_XY2D;
    }
    DataCode dtc2 = dtc;
    if (useJetStreamColorMap && (dtc.dataType==GRB_PRV_WIND_XY2D || dtc.dataType==GRB_WIND_SPEED)) {
        dtc2.dataType = GRB_PRV_WIND_JET;
    }
    DataColors::setColorDataTypeFunction (dtc2);
    
    switch (dtc.dataType) {
        case GRB_PRV_WIND_XY2D :
            windAltitude = dtc.getAltitude ();
            drawColorMapGeneric_2D (pnt,proj,smooth, 
                            DataCode (GRB_WIND_VX, dtc.levelType,dtc.levelValue),
                            DataCode (GRB_WIND_VY, dtc.levelType,dtc.levelValue),
                            DataColors::function_getColor );
            break;
        case GRB_PRV_CUR_XY2D :
            currentAltitude = dtc.getAltitude ();
            drawColorMapGeneric_2D (pnt,proj,smooth, 
                            DataCode (GRB_CUR_VX, dtc.levelType,dtc.levelValue),
                            DataCode (GRB_CUR_VY, dtc.levelType,dtc.levelValue),
                            DataColors::function_getColor );
            break;
        case GRB_PRV_DIFF_TEMPDEW :
            drawColorMapGeneric_Abs_Delta_Data (pnt,proj,smooth,
                            DataCode (GRB_TEMP, dtc.levelType,dtc.levelValue),
                            DataCode (GRB_DEWPOINT, dtc.levelType,dtc.levelValue),
                            DataColors::function_getColor );
            break;
        case GRB_WIND_GUST :
            if (!useGustColorAbsolute) {
                if (hasData (GRB_WIND_VX, LV_ABOV_GND, 10)) {
                    drawColorMapGeneric_Abs_Delta_2D (pnt,proj,smooth,
                            DataCode (GRB_WIND_VX, LV_ABOV_GND, 10),
                            DataCode (GRB_WIND_VY, LV_ABOV_GND, 10),
                            dtc,
                            DataColors::function_getColor );
                    break;
                }
                if (hasData (GRB_WIND_SPEED, LV_ABOV_GND, 10)) {
                    drawColorMapGeneric_Abs_Delta_Data (pnt,proj,smooth,
                            DataCode (GRB_WIND_GUST, dtc.levelType, dtc.levelValue),
                            DataCode (GRB_WIND_SPEED, LV_ABOV_GND, 10),
                            DataColors::function_getColor );
                    break;
                }
            }
            // fall through
        case GRB_WTMP :
        case GRB_TEMP :
        case GRB_CLOUD_TOT : 
        case GRB_PRECIP_TOT :
        case GRB_PRECIP_RATE :
        case GRB_HUMID_REL :
        case GRB_TEMP_POT :
        case GRB_DEWPOINT :
        case GRB_SNOW_DEPTH :
        case GRB_SNOW_CATEG :
        case GRB_FRZRAIN_CATEG :
        case GRB_CAPE :
        case GRB_CIN :
        // added by david
        case GRB_COMP_REFL :
        case GRB_PRV_THETA_E :
        case GRB_WAV_SIG_HT :
        case GRB_WAV_MAX_HT :
        case GRB_WAV_WHITCAP_PROB :
        case GRB_WIND_SPEED :
        case GRB_CUR_SPEED :
            drawColorMapGeneric_1D (pnt,proj,smooth, dtc, DataColors::function_getColor);
            break;
        default :
            break;
    }
}

//==================================================================================
// Waves arrows
//==================================================================================
GribRecord* GribPlot::waveDirRecord (const DataCode &dtc,
                                     GribRecord *&recPer, GribRecord *&recHt)
{
    GribRecord *recDir = nullptr;
    recPer = nullptr;
    recHt  = nullptr;
    if (dtc.dataType == GRB_PRV_WAV_SIG) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_PER,LV_GND_SURF,0), currentDate);
        recHt  = gribReader->getRecord (DataCode(GRB_WAV_SIG_HT,LV_GND_SURF,0), currentDate);
    }
    else if (dtc.dataType == GRB_PRV_WAV_PRIM) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_PRIM_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_PRIM_PER,LV_GND_SURF,0), currentDate);
    }
    else if (dtc.dataType == GRB_PRV_WAV_SCDY) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_SCDY_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_SCDY_PER,LV_GND_SURF,0), currentDate);
    }
    else if (dtc.dataType == GRB_PRV_WAV_MAX) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_MAX_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_MAX_PER,LV_GND_SURF,0), currentDate);
        recHt  = gribReader->getRecord (DataCode(GRB_WAV_MAX_HT,LV_GND_SURF,0), currentDate);
    }
    else if (dtc.dataType == GRB_PRV_WAV_SWL) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_SWL_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_SWL_PER,LV_GND_SURF,0), currentDate);
        recHt  = gribReader->getRecord (DataCode(GRB_WAV_SWL_HT,LV_GND_SURF,0), currentDate);
    }
    else if (dtc.dataType == GRB_PRV_WAV_WND) {
        recDir = gribReader->getRecord (DataCode(GRB_WAV_WND_DIR,LV_GND_SURF,0), currentDate);
        recPer = gribReader->getRecord (DataCode(GRB_WAV_WND_PER,LV_GND_SURF,0), currentDate);
        recHt   = gribReader->getRecord (DataCode(GRB_WAV_WND_HT,LV_GND_SURF,0), currentDate);
    }
    return recDir;
}

void GribPlot::draw_WAVES_Arrows (
                const DataCode &dtc,
                QPainter &pnt, const Projection *proj )
{
    if (!isReaderOk() || dtc.dataType == GRB_TYPE_NOT_DEFINED)
        return;
    QColor waveArrowColor (0,0,0);
    GribRecord *recPer, *recHt;
    GribRecord *recDir = waveDirRecord (dtc, recPer, recHt);
//    if (recDir==NULL || recPer==NULL)
    if (recDir==nullptr)
        return;
    
    int i, j;
    double lon, lat;

    auto draw_wave_arrow = [&] {
        if (recDir->isPointInMap(lon, lat)) {
            double vxy = recDir->getInterpolatedValue(lon, lat, mustInterpolateValues);
            if (GribDataIsDef(vxy)) {
                if (   (!recHt  || recHt->getInterpolatedValue(lon, lat, mustInterpolateValues) >= 0.01)
                    && (!recPer || recPer->getInterpolatedValue(lon, lat, mustInterpolateValues) >= 0.01))
                {
                    drawWaveArrow (pnt, i,j, vxy);
                }
            }
        }
    };

    int W = proj->getW();
    int H = proj->getH();

    bool draw_on_grid = drawWindArrowsOnGrid;
    if (draw_on_grid && !analyseVisibleGridDensity(proj, recDir, currentArrowSpaceOnGrid/2)) {
        draw_on_grid = false;
    }
    
    if (draw_on_grid)
    {	// Flèches uniquement sur les points de la grille
        for (int gj=0; gj<recDir->getNj(); gj++) {
            for (int gi=0; gi<recDir->getNi(); gi++) {
                recDir->getXY(gi, gj, &lon, &lat);
                if (! recDir->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                proj->map2screen(lon, lat, &i,&j);
                if (i > W)
                    proj->map2screen(lon-360, lat, &i,&j);

                draw_wave_arrow();
            }
        }
    }
    else
    {	// Flèches uniformément réparties sur l'écran
        int space = currentArrowSpace;
        for (j=0; j<H; j+=space) {
            for (i=0; i<W; i+=space) {
                proj->screen2map(i,j, &lon, &lat);
                if (!recDir->isXInMap(lon))
                    lon += 360.0;   // tour du monde ?

                draw_wave_arrow();
            }
        }
    }
}

//-----------------------------------------------------------------------------
// GL geometry collectors (see GribPlot.h). They walk exactly the same points
// and shapes as the painter's draw_*_Arrows, but hand the strokes to the
// canvas as instanced segments in projection units instead of rasterizing
// them, so panning is a uniform change and nothing is re-uploaded.
//-----------------------------------------------------------------------------
static void emitMeteoSeg (const Projection *proj,
                          std::vector<LineInstance>& segs,
                          int i, int j,
                          const GriddedPlotter::MeteoSeg& sg)
{
    double u0, v0, u1, v1;
    proj->screenToUnits (i + int (sg.ox0), j + int (sg.oy0), &u0, &v0);
    proj->screenToUnits (i + int (sg.ox1), j + int (sg.oy1), &u1, &v1);
    segs.push_back (LineInstance { float (u0), float (v0),
                                   float (u1), float (v1),
                                   uint8_t (sg.color.red ()),
                                   uint8_t (sg.color.green ()),
                                   uint8_t (sg.color.blue ()),
                                   uint8_t (sg.color.alpha ()),
                                   float (sg.width) });
}

//-----------------------------------------------------------------------------
void GribPlot::collectWindArrows (Altitude altitude,
                                  const Projection *proj,
                                  std::vector<LineInstance>& segs,
                                  bool barbules, const QColor& color)
{
    if (! isReaderOk ())
        return;
    GribRecord *recx = gribReader->getRecord (
                                DataCode (GRB_WIND_VX, altitude), currentDate);
    GribRecord *recy = gribReader->getRecord (
                                DataCode (GRB_WIND_VY, altitude), currentDate);
    bool polar = false;
    if (recx == nullptr || recy == nullptr) {
        polar = true;
        recx = gribReader->getRecord (
                                DataCode (GRB_WIND_SPEED, altitude), currentDate);
        recy = gribReader->getRecord (
                                DataCode (GRB_WIND_DIR, altitude), currentDate);
    }
    if (recx == nullptr || recy == nullptr)
        return;

    auto emitArrow = [&] (int i, int j, double lon, double lat,
                          double vx, double vy) {
        if (polar) {
            // vx is a speed, vy an angle
            const double ang = vy / 180.0 * M_PI;
            const double si = vx * sin (ang), co = vx * cos (ang);
            vx = -si;
            vy = -co;
        }
        std::vector<GriddedPlotter::MeteoSeg> shapes;
        GriddedPlotter::windArrowShapes (vx, vy, lat < 0, barbules,
                                         thinWindArrows, color,
                                         windBarbuleSize, shapes);
        for (const GriddedPlotter::MeteoSeg& sg : shapes)
            emitMeteoSeg (proj, segs, i, j, sg);
    };

    int space;
    if (barbules)
        space = drawWindArrowsOnGrid ? windBarbuleSpaceOnGrid : windBarbuleSpace;
    else
        space = drawWindArrowsOnGrid ? windArrowSpaceOnGrid : windArrowSpace;

    bool draw_on_grid = drawWindArrowsOnGrid;
    if (draw_on_grid && ! analyseVisibleGridDensity (proj, recx, space / 2)) {
        draw_on_grid = false;
        space = barbules ? windBarbuleSpace : windArrowSpace;
    }

    const int W = proj->getW (), H = proj->getH ();
    if (draw_on_grid) {
        for (int gj = 0; gj < recx->getNj (); gj++) {
            for (int gi = 0; gi < recx->getNi (); gi++) {
                double lon, lat;
                recx->getXY (gi, gj, &lon, &lat);
                if (! recx->isXInMap (lon))
                    lon += 360.0;
                int i, j;
                proj->map2screen (lon, lat, &i, &j);
                if (i > W)
                    proj->map2screen (lon - 360, lat, &i, &j);
                if (! recx->isPointInMap (lon, lat))
                    continue;
                const double vx = recx->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                const double vy = recy->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                if (GribDataIsDef (vx) && GribDataIsDef (vy))
                    emitArrow (i, j, lon, lat, vx, vy);
            }
        }
    }
    else {
        for (int j = 0; j < H; j += space) {
            for (int i = 0; i < W; i += space) {
                double lon, lat;
                proj->screen2map (i, j, &lon, &lat);
                if (! recx->isXInMap (lon))
                    lon += 360.0;
                if (! recx->isPointInMap (lon, lat))
                    continue;
                const double vx = recx->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                const double vy = recy->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                if (GribDataIsDef (vx) && GribDataIsDef (vy))
                    emitArrow (i, j, lon, lat, vx, vy);
            }
        }
    }
}

//-----------------------------------------------------------------------------
void GribPlot::collectWaveArrows (const DataCode &dtc,
                                  const Projection *proj,
                                  std::vector<LineInstance>& segs)
{
    if (! isReaderOk () || dtc.dataType == GRB_TYPE_NOT_DEFINED)
        return;
    GribRecord *recPer, *recHt;
    GribRecord *recDir = waveDirRecord (dtc, recPer, recHt);
    if (recDir == nullptr)
        return;

    auto emitArrow = [&] (int i, int j, double lon, double lat) {
        if (! recDir->isPointInMap (lon, lat))
            return;
        const double vxy = recDir->getInterpolatedValue (lon, lat,
                                    mustInterpolateValues);
        if (! GribDataIsDef (vxy))
            return;
        if (recHt && recHt->getInterpolatedValue (lon, lat,
                        mustInterpolateValues) < 0.01)
            return;
        if (recPer && recPer->getInterpolatedValue (lon, lat,
                        mustInterpolateValues) < 0.01)
            return;
        std::vector<GriddedPlotter::MeteoSeg> shapes;
        GriddedPlotter::waveArrowShapes (vxy, windArrowSize,
                                         QColor (255, 0, 255), shapes);
        for (const GriddedPlotter::MeteoSeg& sg : shapes)
            emitMeteoSeg (proj, segs, i, j, sg);
    };

    const int W = proj->getW (), H = proj->getH ();
    bool draw_on_grid = drawWindArrowsOnGrid;
    if (draw_on_grid
        && ! analyseVisibleGridDensity (proj, recDir, currentArrowSpaceOnGrid / 2))
        draw_on_grid = false;

    if (draw_on_grid) {
        for (int gj = 0; gj < recDir->getNj (); gj++) {
            for (int gi = 0; gi < recDir->getNi (); gi++) {
                double lon, lat;
                recDir->getXY (gi, gj, &lon, &lat);
                if (! recDir->isXInMap (lon))
                    lon += 360.0;
                int i, j;
                proj->map2screen (lon, lat, &i, &j);
                if (i > W)
                    proj->map2screen (lon - 360, lat, &i, &j);
                emitArrow (i, j, lon, lat);
            }
        }
    }
    else {
        const int space = currentArrowSpace;
        for (int j = 0; j < H; j += space) {
            for (int i = 0; i < W; i += space) {
                double lon, lat;
                proj->screen2map (i, j, &lon, &lat);
                if (! recDir->isXInMap (lon))
                    lon += 360.0;
                emitArrow (i, j, lon, lat);
            }
        }
    }
}

//-----------------------------------------------------------------------------
void GribPlot::collectCurrentArrows (Altitude altitude,
                                     const Projection *proj,
                                     std::vector<LineInstance>& segs,
                                     const QColor& color)
{
    if (! isReaderOk ())
        return;
    GribRecord *recx = gribReader->getRecord (
                                DataCode (GRB_CUR_VX, altitude), currentDate);
    GribRecord *recy = gribReader->getRecord (
                                DataCode (GRB_CUR_VY, altitude), currentDate);
    bool polar = false;
    if (recx == nullptr || recy == nullptr) {
        polar = true;
        recx = gribReader->getRecord (
                                DataCode (GRB_CUR_SPEED, altitude), currentDate);
        recy = gribReader->getRecord (
                                DataCode (GRB_CUR_DIR, altitude), currentDate);
    }
    if (recx == nullptr || recy == nullptr)
        return;

    auto emitArrow = [&] (int i, int j, double lon, double lat,
                          double vx, double vy) {
        if (polar) {
            const double ang = vy / 180.0 * M_PI;
            const double si = vx * sin (ang), co = vx * cos (ang);
            vx = -si;
            vy = -co;
        }
        std::vector<GriddedPlotter::MeteoSeg> shapes;
        GriddedPlotter::currentArrowShapes (vx, vy, color, shapes);
        for (const GriddedPlotter::MeteoSeg& sg : shapes)
            emitMeteoSeg (proj, segs, i, j, sg);
    };

    bool draw_on_grid = drawCurrentArrowsOnGrid;
    if (draw_on_grid
        && ! analyseVisibleGridDensity (proj, recx, currentArrowSpaceOnGrid / 2))
        draw_on_grid = false;

    const int W = proj->getW (), H = proj->getH ();
    if (draw_on_grid) {
        for (int gj = 0; gj < recx->getNj (); gj++) {
            for (int gi = 0; gi < recx->getNi (); gi++) {
                double lon, lat;
                recx->getXY (gi, gj, &lon, &lat);
                if (! recx->isXInMap (lon))
                    lon += 360.0;
                int i, j;
                proj->map2screen (lon, lat, &i, &j);
                if (! recx->isPointInMap (lon, lat))
                    continue;
                const double vx = recx->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                const double vy = recy->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                if (GribDataIsDef (vx) && GribDataIsDef (vy))
                    emitArrow (i, j, lon, lat, vx, vy);
            }
        }
    }
    else {
        const int space = currentArrowSpace;
        for (int j = 0; j < H; j += space) {
            for (int i = 0; i < W; i += space) {
                double lon, lat;
                proj->screen2map (i, j, &lon, &lat);
                if (! recx->isXInMap (lon))
                    lon += 360.0;
                if (! recx->isPointInMap (lon, lat))
                    continue;
                const double vx = recx->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                const double vy = recy->getInterpolatedValue (lon, lat,
                                            mustInterpolateValues);
                if (GribDataIsDef (vx) && GribDataIsDef (vy))
                    emitArrow (i, j, lon, lat, vx, vy);
            }
        }
    }
}
