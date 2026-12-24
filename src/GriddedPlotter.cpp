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

#include "GriddedPlotter.h"
#include "DataQString.h"

/* Longueur de fleche courant */
#define LF_MINC_A	3.
#define LF_MAXC_A	14.
#define LF_MINC		0.05
#define	LF_MAXC		0.5

/* Largeur de fleche courant */
#define QF_MINC_A	2.
#define QF_MAXC_A	14.
#define QF_MINC		0.5
#define QF_MAXC		10.

/* Tete de fleche */
#define TF_MINC_A	1.0
#define TF_MAXC_A	4.0
#define TF_MINC		0.5
#define TF_MAXC		8.0

//--------------------------------------------------------------------
GriddedPlotter::GriddedPlotter ()
{
    fastInterpolation = true;
    windAltitude = Altitude (LV_TYPE_NOT_DEFINED,0);
    
    windArrowSpace = 28;      // distance mini entre flèches
    windBarbuleSpace = 34;    // distance mini entre flèches
    
    windArrowSpaceOnGrid = 20;      // distance mini entre flèches
    windBarbuleSpaceOnGrid = 28;    // distance mini entre flèches
    
    windArrowSize = 14;       // longueur des flèches
    windBarbuleSize = 26;     // longueur des flèches avec barbules

    currentArrowSpace = 28;      // distance mini entre flèches
    currentArrowSpaceOnGrid = 20;      // distance mini entre flèches
    
    GriddedPlotter::updateGraphicsParameters ();
    
    useJetStreamColorMap = false;
    setUseGustColorAbsolute(Util::getSetting("useAbsoluteGustSpeed", true).toBool());
}

//--------------------------------------------------------------------
GriddedPlotter::~GriddedPlotter ()
{
    listDates.clear();
}
//---------------------------------------------------
void GriddedPlotter::setUseGustColorAbsolute (bool b)
{
    useGustColorAbsolute = b;
    if (b)
        colors_Gust.readFile (Util::pathColors()+"colors_wind_kts.txt", 1.852/3.6, 0);
    else
        colors_Gust.readFile (Util::pathColors()+"colors_gust_kts.txt", 1.852/3.6, 0);
}
//---------------------------------------------------
void GriddedPlotter::updateGraphicsParameters ()
{
    setCloudsColorMode ("cloudsColorMode");	
    thinWindArrows = Util::getSetting("thinWindArrows", false).toBool();
}

//==================================================================================
// Flèches de direction du vent
//==================================================================================
void GriddedPlotter::drawTransformedLine( QPainter &pnt,
        double si, double co,int di, int dj, int i,int j, int k,int l)
{
//     int ii, jj, kk, ll;
//     ii = (int) (i*co-j*si +0.5) + di;
//     jj = (int) (i*si+j*co +0.5) + dj;
//     kk = (int) (k*co-l*si +0.5) + di;
//     ll = (int) (k*si+l*co +0.5) + dj;
    double ii, jj, kk, ll;
    ii = i*co-j*si + di;
    jj = i*si+j*co  + dj;
    kk = k*co-l*si + di;
    ll = k*si+l*co + dj;
    // Clip forcé à cause d'un bug qpixmap sous windows
    int w = pnt.device()->width();
    int h = pnt.device()->height();
    if (       Util::isInRange(ii, 0, w)
            && Util::isInRange(kk, 0, w)
            && Util::isInRange(jj, 0, h)
            && Util::isInRange(ll, 0, h) )
        pnt.drawLine(ii, jj, kk, ll);
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawTransformedLine( QPainter &pnt,
        double ang, int i, int j, double size, int k, double l)
{
    double si=sin(ang), co=cos(ang);
    int dec = -size/2;
    drawTransformedLine(pnt, si,co, i,j,  dec,0, dec+size, 0);   // hampe

    drawTransformedLine(pnt, si,co, i,j,  dec,0, dec+k, l);   // flèche
    drawTransformedLine(pnt, si,co, i,j,  dec,0, dec+k,-l);   // flèche
}

//-----------------------------------------------------------------------------
void GriddedPlotter::waveArrowShapes (double dir, int size,
                                      const QColor& color,
                                      std::vector<MeteoSeg>& out)
{
    // Fixed-size fuchsia arrow (drawWaveArrow): shaft + two head strokes,
    // rotated by the wave direction.
    const double ang = (dir - 90) / 180.0 * M_PI;
    const double si = sin (ang), co = cos (ang);
    const int dec = -size / 2;
    const int width = 1;
    auto add = [&] (double ox0, double oy0, double ox1, double oy1) {
        out.push_back (MeteoSeg { ox0 * co - oy0 * si, ox0 * si + oy0 * co,
                                  ox1 * co - oy1 * si, ox1 * si + oy1 * co,
                                  width, color });
    };
    add (dec, 0, dec + size, 0);
    add (dec, 0, dec + 5, 2);
    add (dec, 0, dec + 5, -2);
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawWaveArrow (QPainter &pnt, int i, int j, double dir)
{
    std::vector<MeteoSeg> segs;
    waveArrowShapes (dir, windArrowSize, QColor (255, 0, 255), segs);
    for (const MeteoSeg& sg : segs) {
        QPen pen (sg.color);
        pen.setWidth (sg.width);
        pnt.setPen (pen);
        pnt.drawLine (i + int (sg.ox0), j + int (sg.oy0),
                      i + int (sg.ox1), j + int (sg.oy1));
    }
}

//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
void GriddedPlotter::currentArrowShapes (double vx, double vy,
                                         const QColor& color,
                                         std::vector<MeteoSeg>& out)
{
    const double vkn = sqrt (vx * vx + vy * vy) * 3.6 / 1.852;
    // Unlike the wind, the current arrow follows the current vector.
    const double ang = atan2 (vy, -vx);
    const double si = sin (ang), co = cos (ang);

    double tf_a = (TF_MAXC_A - TF_MINC_A) / (TF_MAXC - TF_MINC);
    double tf_b = TF_MAXC_A - TF_MAXC * tf_a;
    double qf_a = (QF_MAXC_A - QF_MINC_A) / (QF_MAXC - QF_MINC);
    double qf_b = QF_MAXC_A - QF_MAXC * qf_a;
    double lf_a = (LF_MAXC_A - LF_MINC_A) / (LF_MAXC - LF_MINC);
    double lf_b = LF_MAXC_A - LF_MAXC * lf_a;
    double coefLen;
    double ytt, yqt;

    if (vkn > LF_MAXC)
        coefLen = lf_a * LF_MAXC + lf_b;
    else if (vkn < LF_MINC)
        coefLen = lf_a * LF_MINC + lf_b;
    else
        coefLen = lf_a * vkn + lf_b;

    if (vkn > QF_MAXC)
        yqt = qf_a * QF_MAXC + qf_b;
    else if (vkn < QF_MINC)
        yqt = qf_a * QF_MINC + qf_b;
    else
        yqt = qf_a * vkn + qf_b;

    if (vkn > TF_MAXC)
        ytt = tf_a * TF_MAXC + tf_b;
    else if (vkn < TF_MINC)
        ytt = tf_a * TF_MINC + tf_b;
    else
        ytt = tf_a * vkn + tf_b;

    coefLen = 1.4 * coefLen;
    const int width = int (yqt);
    const int len = int (coefLen);
    const int dec = -len / 2;
    auto add = [&] (double ox0, double oy0, double ox1, double oy1) {
        out.push_back (MeteoSeg { ox0 * co - oy0 * si, ox0 * si + oy0 * co,
                                  ox1 * co - oy1 * si, ox1 * si + oy1 * co,
                                  width, color });
    };
    if (vkn < LF_MINC) {
        // Very weak current: a small circle.
        const int r = 5;
        for (int k = 0; k < 12; k++) {
            const double a0 = 2 * M_PI * k / 12, a1 = 2 * M_PI * (k + 1) / 12;
            add (r * cos (a0), r * sin (a0), r * cos (a1), r * sin (a1));
        }
        return;
    }
    add (dec, 0, dec + len, 0);
    add (dec, 0, dec + 5, 2 * ytt);
    add (dec, 0, dec + 5, -2 * ytt);
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawCurrentArrow (QPainter &pnt, int i, int j,
                                       double cx, double cy)
{
    std::vector<MeteoSeg> segs;
    currentArrowShapes (cx, cy, QColor (0, 0, 255), segs);
    for (const MeteoSeg& sg : segs) {
        QPen pen (sg.color);
        pen.setWidth (sg.width);
        pnt.setPen (pen);
        pnt.drawLine (i + int (sg.ox0), j + int (sg.oy0),
                      i + int (sg.ox1), j + int (sg.oy1));
    }
}

//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
// Called from MeteoTable
void GriddedPlotter::drawCurrentArrow (
            QPainter &pnt,
            int i, int j, double cx, double cy,
            bool /*south*/,
            const QColor& arrowColor
    )
{
    double vkn = sqrt(cx*cx+cy*cy)*3.6/1.852;
    double ang = atan2(cy, -cx);  // unlike wind, arrows follows the current

    QPen pen( arrowColor);
    pen.setWidth (2);
    pnt.setPen(pen);
    pnt.setBrush(Qt::NoBrush);

    if (vkn < LF_MINC)
    {
        int r = 5;     // courant très faible, dessine un cercle
        pnt.drawEllipse(i-r,j-r,2*r,2*r);
    }
    else {
        // Flèche centrée sur l'origine
        drawTransformedLine(pnt, ang, i, j, windArrowSize, 5, 2);
    }
}

//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
void GriddedPlotter::windArrowShapes (double vx, double vy, bool south,
                                      bool barbules, bool thin,
                                      const QColor& color, int barbuleSize,
                                      std::vector<MeteoSeg>& out)
{
    if (! GribDataIsDef (vx) || ! GribDataIsDef (vy))
        return;
    const double vkn = sqrt (vx * vx + vy * vy) * 3.6 / 1.852;
    const double ang = atan2 (vy, -vx);
    const double si = sin (ang), co = cos (ang);

    QColor col = color;
    const int width = thin ? 1 : 2;
    if (thin && barbules)
        col = QColor (40, 40, 40);     // thin barbs are drawn dark
    auto add = [&] (double ox0, double oy0, double ox1, double oy1) {
        out.push_back (MeteoSeg { ox0 * co - oy0 * si, ox0 * si + oy0 * co,
                                  ox1 * co - oy1 * si, ox1 * si + oy1 * co,
                                  width, col });
    };

    if (vkn < 1) {
        // Very weak wind: a small circle.
        const int r = 5;
        for (int k = 0; k < 12; k++) {
            const double a0 = 2 * M_PI * k / 12, a1 = 2 * M_PI * (k + 1) / 12;
            add (r * cos (a0), r * sin (a0), r * cos (a1), r * sin (a1));
        }
        return;
    }

    const int dec = -barbuleSize / 2;
    add (dec, 0, dec + barbuleSize, 0);          // shaft
    if (!barbules) {
        add (dec, 0, dec + 5, 2);
        add (dec, 0, dec + 5, -2);
        return;
    }
    if (!thin) {
        add (dec, 0, dec + 5, 2);
        add (dec, 0, dec + 5, -2);
    }
    const int s = south ? -1 : 1;
    auto petite   = [&] (int b) { add (b, 0, b + 2, s * 5); };
    auto grande   = [&] (int b) { add (b, 0, b + 4, s * 10); };
    auto triangle = [&] (int b) { add (b, 0, b + 4, s * 10);
                                  add (b + 8, 0, b + 4, s * 10); };

    int b1 = dec + barbuleSize - 4;
    if (vkn >= 7.5 && vkn < 45)
        b1 = dec + barbuleSize;   // first barbule further out above 10 kts
    if (vkn < 7.5)            { petite (b1); }
    else if (vkn < 12.5)      { grande (b1); }
    else if (vkn < 17.5)      { grande (b1); petite (b1 - 4); }
    else if (vkn < 22.5)      { grande (b1); grande (b1 - 4); }
    else if (vkn < 27.5)      { grande (b1); grande (b1 - 4); petite (b1 - 8); }
    else if (vkn < 32.5)      { grande (b1); grande (b1 - 4); grande (b1 - 8); }
    else if (vkn < 37.5)      { grande (b1); grande (b1 - 4); grande (b1 - 8);
                                petite (b1 - 12); }
    else if (vkn < 45)        { grande (b1); grande (b1 - 4); grande (b1 - 8);
                                grande (b1 - 12); }
    else if (vkn < 55)        { triangle (b1 - 4); }
    else if (vkn < 65)        { triangle (b1 - 4); grande (b1 - 8); }
    else if (vkn < 75)        { triangle (b1 - 4); grande (b1 - 8); grande (b1 - 12); }
    else if (vkn < 85)        { triangle (b1 - 4); grande (b1 - 8); grande (b1 - 12);
                                grande (b1 - 16); }
    else                      { triangle (b1 - 4); triangle (b1 - 12); }
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawWindArrow (QPainter &pnt, int i, int j,
                                    double vx, double vy)
{
    std::vector<MeteoSeg> segs;
    windArrowShapes (vx, vy, false, false, thinWindArrows, windArrowColor,
                     windArrowSize, segs);
    for (const MeteoSeg& sg : segs) {
        QPen pen (sg.color);
        pen.setWidth (sg.width);
        pnt.setPen (pen);
        pnt.drawLine (i + int (sg.ox0), j + int (sg.oy0),
                      i + int (sg.ox1), j + int (sg.oy1));
    }
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawWindArrowWithBarbs (
            QPainter &pnt, int i, int j, double vx, double vy,
            bool south, const QColor& arrowColor)
{
    GriddedPlotter::drawWindArrowWithBarbs_static (
                    pnt, i, j, vx, vy, south, arrowColor,
                    this->windBarbuleSize, this->thinWindArrows);
}

//-----------------------------------------------------------------------------
void GriddedPlotter::drawWindArrowWithBarbs_static (
                    QPainter &pnt, int i, int j, double vx, double vy,
                    bool south, const QColor& arrowColor,
                    int  windBarbuleSize, bool thinWindArrows)
{
    std::vector<MeteoSeg> segs;
    windArrowShapes (vx, vy, south, true, thinWindArrows, arrowColor,
                     windBarbuleSize, segs);
    for (const MeteoSeg& sg : segs) {
        QPen pen (sg.color);
        pen.setWidth (sg.width);
        pnt.setPen (pen);
        pnt.setBrush (Qt::NoBrush);
        pnt.drawLine (i + int (sg.ox0), j + int (sg.oy0),
                      i + int (sg.ox1), j + int (sg.oy1));
    }
}

//---------------------------------------------------------------
void GriddedPlotter::drawPetiteBarbule(QPainter &pnt, bool south,
                    double si, double co, int di, int dj, int b)
{
    if (south)
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+2, -5);
    else
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+2, 5);
}
//---------------------------------------------------------------
void GriddedPlotter::drawGrandeBarbule(QPainter &pnt, bool south,
                    double si, double co, int di, int dj, int b)
{
    if (south)
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+4,-10);
    else
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+4,10);
}
//---------------------------------------------------------------
void GriddedPlotter::drawTriangle(QPainter &pnt, bool south,
                    double si, double co, int di, int dj, int b)
{
    if (south) {
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+4,-10);
        drawTransformedLine(pnt, si,co, di,dj,  b+8,0,  b+4,-10);
    }
    else {
        drawTransformedLine(pnt, si,co, di,dj,  b,0,  b+4,10);
        drawTransformedLine(pnt, si,co, di,dj,  b+8,0,  b+4,10);
    }
}

//==========================================================================
// Rectangle translucide sur la zone couverte par les données
void GriddedPlotter::draw_CoveredZone 
                        (QPainter &pnt, const Projection *proj)
{
    GriddedReader *reader = getReader ();
    if (reader == nullptr) {
        return;
    }   
    double x0,y0, x1,y1;
    int i, j, k,l;
    if (reader->getZoneExtension(&x0,&y0, &x1,&y1))
    {
        pnt.setPen(QColor(120, 120,120));
        pnt.setBrush(QColor(255,255,255,40));
        proj->map2screen(x0,y0, &i, &j);
        proj->map2screen(x1,y1, &k, &l);
        pnt.drawRect(i, j, k-i, l-j);
        proj->map2screen(x0-360.0,y0, &i, &j);
        proj->map2screen(x1-360.0,y1, &k, &l);
        pnt.drawRect(i, j, k-i, l-j);
    }
}

//-----------------------------------------------------------------------------
// GL version of draw_CoveredZone: the translucent rectangle and its outline
// in projection units, so a pan only moves shader uniforms. The quad corners
// come from screenToUnits() on the projected screen rect, i.e. exactly the
// rectangle the painter draws, on any projection.
//-----------------------------------------------------------------------------
void GriddedPlotter::collectCoveredZone (const Projection *proj,
                                         std::vector<LineInstance>& segs,
                                         std::vector<float>& fills)
{
    GriddedReader *reader = getReader ();
    if (reader == nullptr)
        return;
    double x0, y0, x1, y1;
    if (! reader->getZoneExtension (&x0, &y0, &x1, &y1))
        return;

    const QColor fillCol (255, 255, 255, 40);
    const QColor lineCol (120, 120, 120);
    for (int shift = 0; shift <= 1; shift++) {
        const double sx = -360.0 * shift;
        int i, j, k, l;
        proj->map2screen (x0 + sx, y0, &i, &j);
        proj->map2screen (x1 + sx, y1, &k, &l);
        double u0, v0, u1, v1;
        proj->screenToUnits (i, j, &u0, &v0);
        proj->screenToUnits (k, l, &u1, &v1);
        const float fr = float (fillCol.redF ()),   fg = float (fillCol.greenF ());
        const float fb = float (fillCol.blueF ()),  fa = float (fillCol.alphaF ());
        const float uv[4][2] = { { u0, v0 }, { u1, v0 }, { u0, v1 }, { u1, v1 } };
        const int tri[6] = { 0, 1, 2, 1, 3, 2 };
        for (int t = 0; t < 6; t++) {
            fills.push_back (uv[tri[t]][0]);
            fills.push_back (uv[tri[t]][1]);
            fills.push_back (fr); fills.push_back (fg);
            fills.push_back (fb); fills.push_back (fa);
        }
        const int edge[4][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 } };
        for (int e = 0; e < 4; e++) {
            const float *a = uv[edge[e][0]];
            const float *b = uv[edge[e][1]];
            segs.push_back (LineInstance { float (a[0]), float (a[1]),
                                           float (b[0]), float (b[1]),
                                           uint8_t (lineCol.red ()),
                                           uint8_t (lineCol.green ()),
                                           uint8_t (lineCol.blue ()),
                                           uint8_t (lineCol.alpha ()),
                                           1.0f });
        }
    }
}

//==========================================================================
// draw colored map

//--------------------------------------------------------------------------
// Carte de couleurs générique en dimension 1
//--------------------------------------------------------------------------
void  GriddedPlotter::drawColorMapGeneric_1D (
        QPainter &pnt, const Projection *proj, bool smooth,
        DataCode dtc,
        QRgb (DataColors::*function_getColor) (double v, bool smooth)
    )
{
    //DBGQS (Util::formatDateTimeLong(currentDate)); 
    assert( getReader() != nullptr);
    GriddedRecord *rec = getReader()->getRecord (dtc, currentDate);
    if (rec == nullptr)
        return;
    int i, j;
    double lon, lat, v;
    int W = proj->getW();
    int H = proj->getH();
    QRgb   rgb;
    QImage image(W, H, QImage::Format_ARGB32);
    image.fill (qRgba (0, 0, 0, 0));
    // On cylindrical projections longitude only depends on the column and
    // latitude only on the row: computing them once per axis avoids calling
    // screen2map() for every 2x2 block of the (large) layer image. Write the
    // four pixels of each block straight into the scanlines instead of the
    // bounds-checked QImage::setPixel() calls.
    const bool cylindrical = proj->isCylindrical ();
    std::vector<double> colLon, rowLat;
    if (cylindrical) {
        colLon.resize (size_t ((W + 1) / 2));
        rowLat.resize (size_t ((H + 1) / 2));
        for (i = 0; i < W - 1; i += 2) {
            double x = 0, y = 0;
            proj->screen2map (i, 0, &x, &y);
            if (! rec->isXInMap (x))
                x += 360.0;    // tour complet ?
            colLon[size_t (i / 2)] = x;
        }
        for (j = 0; j < H - 1; j += 2) {
            double x = 0, y = 0;
            proj->screen2map (0, j, &x, &y);
            rowLat[size_t (j / 2)] = y;
        }
    }
    for (j = 0; j < H - 1; j += 2) {
        QRgb *row0 = reinterpret_cast<QRgb *> (image.scanLine (j));
        QRgb *row1 = reinterpret_cast<QRgb *> (image.scanLine (j + 1));
        for (i = 0; i < W - 1; i += 2) {
            if (cylindrical) {
                lon = colLon[size_t (i / 2)];
                lat = rowLat[size_t (j / 2)];
            } else {
                proj->screen2map (i, j, &lon, &lat);
                if (! rec->isXInMap (lon))
                    lon += 360.0;    // tour complet ?
            }
            if (rec->isPointInMap (lon, lat)) {
                v = rec->getInterpolatedValue (lon, lat, mustInterpolateValues);
                if (GribDataIsDef (v)) {
                    rgb = (this->*function_getColor) (v, smooth);
                    row0[i] = row0[i + 1] = rgb;
                    row1[i] = row1[i + 1] = rgb;
                }
            }
        }
    }
    pnt.drawImage (0, 0, image);
}
//--------------------------------------------------------------------------
// Carte de couleurs générique en dimension 2
//--------------------------------------------------------------------------
void  GriddedPlotter::drawColorMapGeneric_2D (
        QPainter &pnt, const Projection *proj, bool smooth,
        DataCode dtcX, DataCode dtcY, 
        QRgb (DataColors::*function_getColor) (double v, bool smooth)
    )
{
    assert( getReader() != nullptr);
    //DBGQS (Util::formatDateTimeLong(currentDate)); 
    GriddedRecord *recX = getReader()->getRecord (dtcX, currentDate);
    GriddedRecord *recY = getReader()->getRecord (dtcY, currentDate);
    if (recX == nullptr || recY == nullptr)
        return;
    int i, j;
    double lon, lat, vx, vy, v;
    int W = proj->getW();
    int H = proj->getH();
    QRgb   rgb;
    QImage image(W, H, QImage::Format_ARGB32);
    image.fill (qRgba (0, 0, 0, 0));
    // Same separable-coordinate + direct-scanline optimization as the 1D
    // colormap above (wind speed is the hot path on large layers).
    const bool cylindrical = proj->isCylindrical ();
    std::vector<double> colLon, rowLat;
    if (cylindrical) {
        colLon.resize (size_t ((W + 1) / 2));
        rowLat.resize (size_t ((H + 1) / 2));
        for (i = 0; i < W - 1; i += 2) {
            double x = 0, y = 0;
            proj->screen2map (i, 0, &x, &y);
            if (! recX->isXInMap (x))
                x += 360.0;    // tour complet ?
            colLon[size_t (i / 2)] = x;
        }
        for (j = 0; j < H - 1; j += 2) {
            double x = 0, y = 0;
            proj->screen2map (0, j, &x, &y);
            rowLat[size_t (j / 2)] = y;
        }
    }
    for (j = 0; j < H - 1; j += 2) {
        QRgb *row0 = reinterpret_cast<QRgb *> (image.scanLine (j));
        QRgb *row1 = reinterpret_cast<QRgb *> (image.scanLine (j + 1));
        for (i = 0; i < W - 1; i += 2) {
            if (cylindrical) {
                lon = colLon[size_t (i / 2)];
                lat = rowLat[size_t (j / 2)];
            } else {
                proj->screen2map (i, j, &lon, &lat);
                if (! recX->isXInMap (lon))
                    lon += 360.0;    // tour complet ?
            }
            if (recX->isPointInMap (lon, lat)) {
                vx = recX->getInterpolatedValue (lon, lat, mustInterpolateValues);
                vy = recY->getInterpolatedValue (lon, lat, mustInterpolateValues);
                if (GribDataIsDef (vx) && GribDataIsDef (vy)) {
                    v = sqrt (vx*vx + vy*vy);
                    rgb = (this->*function_getColor) (v, smooth);
                    row0[i] = row0[i + 1] = rgb;
                    row1[i] = row1[i + 1] = rgb;
                }
            }
        }
    }
    pnt.drawImage (0, 0, image);
}

//--------------------------------------------------------------------------
//--------------------------------------------------------------------------
void  GriddedPlotter::drawColorMapGeneric_Abs_Delta_2D (
        QPainter &pnt, const Projection *proj, bool smooth,
        DataCode dtcX, DataCode dtcY, DataCode dtc2,
        QRgb (DataColors::*function_getColor) (double v, bool smooth)
    )
{
    assert( getReader() != nullptr);
    GriddedRecord *recX = getReader()->getRecord (dtcX, currentDate);
    GriddedRecord *recY = getReader()->getRecord (dtcY, currentDate);
    if (recX == nullptr || recY == nullptr)
        return;

    GriddedRecord *rec2 = getReader()->getRecord (dtc2, currentDate);
    if (rec2 == nullptr )
        return;

    int i, j;
    double lon, lat;
    int W = proj->getW();
    int H = proj->getH();
    QRgb   rgb;
    QImage *image = new QImage(W,H,QImage::Format_ARGB32);
    image->fill( qRgba(0,0,0,0));
    for (i=0; i<W-1; i+=2) {
        for (j=0; j<H-1; j+=2)
        {
            proj->screen2map(i,j, &lon, &lat);

            if (! recX->isXInMap(lon))
                lon += 360.0;    // tour complet ?
            if (recX->isPointInMap(lon, lat))
            {
                double vx = recX->getInterpolatedValue (lon, lat, mustInterpolateValues);
                double vy = recY->getInterpolatedValue (lon, lat, mustInterpolateValues);
                double v2 = rec2->getInterpolatedValue (lon, lat, mustInterpolateValues);

                if (GribDataIsDef(vx) && GribDataIsDef(vy) && GribDataIsDef(v2))
                {
                    double v = fabs(sqrt(vx*vx+vy*vy) -v2);
                    rgb = (this->*function_getColor) (v, smooth);
                    image->setPixel(i,  j, rgb);
                    image->setPixel(i+1,j, rgb);
                    image->setPixel(i,  j+1, rgb);
                    image->setPixel(i+1,j+1, rgb);
                }
            }
        }
    }
    pnt.drawImage(0,0,*image);
    delete image;
}
//--------------------------------------------------------------------------
// Carte de couleurs générique de la différence entre 2 champs
//--------------------------------------------------------------------------
void  GriddedPlotter::drawColorMapGeneric_Abs_Delta_Data (
        QPainter &pnt, const Projection *proj, bool smooth,
        DataCode dtc1, DataCode dtc2, 
        QRgb (DataColors::*function_getColor) (double v, bool smooth)
    )
{
    assert( getReader() != nullptr);
    GriddedRecord *rec1 = getReader()->getRecord (dtc1, currentDate);
    GriddedRecord *rec2 = getReader()->getRecord (dtc2, currentDate);
    if (rec1 == nullptr || rec2 == nullptr )
        return;
    int i, j;
    double lon, lat;
    int W = proj->getW();
    int H = proj->getH();
    QRgb   rgb;
    QImage *image = new QImage(W,H,QImage::Format_ARGB32);
    image->fill( qRgba(0,0,0,0));
    for (i=0; i<W-1; i+=2) {
        for (j=0; j<H-1; j+=2)
        {
            proj->screen2map(i,j, &lon, &lat);
            
            if (! rec1->isXInMap(lon))
                lon += 360.0;    // tour complet ?
            if (rec1->isPointInMap(lon, lat))
            {
                double vx = rec1->getInterpolatedValue (lon, lat, mustInterpolateValues);
                double vy = rec2->getInterpolatedValue (lon, lat, mustInterpolateValues);

                if (GribDataIsDef(vx) && GribDataIsDef(vy))
                {
                    double v = fabs(vx-vy);
                    rgb = (this->*function_getColor) (v, smooth);
                    image->setPixel(i,  j, rgb);
                    image->setPixel(i+1,j, rgb);
                    image->setPixel(i,  j+1, rgb);
                    image->setPixel(i+1,j+1, rgb);
                }
            }
        }
    }
    pnt.drawImage(0,0,*image);
    delete image;
}


//-------------------------------------------------------------------------
void GriddedPlotter::draw_listIsolines (
                        std::vector <IsoLine *> & listIsolines,
                        QPainter &pnt, const Projection *proj)
{
    for(auto & listIsoline : listIsolines)
    {
        listIsoline->drawIsoLine (pnt, proj);
    }
}
//--------------------------------------------------------------------------
void GriddedPlotter::draw_listIsolines_labels (
                        std::vector <IsoLine *>  & listIsolines,
                        double coef,
                        double offset,
                        QColor &color,
                        QPainter &pnt, const Projection *proj, 
                        int density 	// default -1
                    )
{
    int nbseg = 0;
    for(auto & listIsoline : listIsolines)
    {
        nbseg += listIsoline->getNbSegments();
    }
    int nbpix = proj->getW()*proj->getH();
    if (nbpix == 0)
        return;
    if (density <= 0) {
        double r = (double)nbseg/nbpix *1000;
        double dens = 10;
        density =  (int) (r*dens +0.5);
        if (density < 20)
            density = 20;
    }
    std::vector <QRect> overlap;
    int first = 0;
    for(auto & listIsoline : listIsolines)
    {
        first += 20;
        listIsoline->drawIsoLineLabels (pnt, overlap, color, proj, density, first, coef,offset);
    }
}
//----------------------------------------------------
void GriddedPlotter::complete_listIsolines (
                std::vector <IsoLine *> *listIsolines,
                DataCode dtc,
                double dataMin, double dataMax, double dataStep, 
                const Projection *proj
) {
    Util::cleanVectorPointers (*listIsolines);    
    GriddedReader *reader = getReader ();
    if (reader == nullptr)
        return;

    GriddedRecord *rec = reader->getRecord (dtc, currentDate);
    if (rec == nullptr)
        return;

    int deltaI, deltaJ;
    analyseVisibleGridDensity (proj, rec, 16, &deltaI, &deltaJ);
    //DBG("deltaI=%d deltaJ=%d", deltaI, deltaJ);
    IsoLine *iso;
    for (double val=dataMin; val<=dataMax; val += dataStep)
    {
        iso = new IsoLine (val, rec, deltaI, deltaJ);
        if (iso->getNbSegments()>0)
            listIsolines->push_back (iso);
        else
            delete iso;
    }
}
//-----------------------------------------------------------------
void GriddedPlotter::analyseVisibleGridDensity 
        (const Projection *proj, GriddedRecord *rec, 
         double coef, int *deltaI, int *deltaJ) const 
{
    int i0, j0, i1, j1;
    double x0,y0, x1,y1;
    i0 = proj->getW()/2;
    j0 = proj->getH()/2;
    i1 = i0+1;
    j1 = j0+1;
    proj->screen2map (i0,j0, &x0,&y0);
    proj->screen2map (i1,j1, &x1,&y1);
    double dx = fabs(x1-x0);
    double dy = fabs(y1-y0);
    double densx = dx/rec->getDeltaX();
    double densy = dy/rec->getDeltaY();
    //DBG("dx=%g  dy=%g",  dx,dy);
    //DBG("densx=%g  densy=%g",  densx,densy);
    *deltaI = (int)(coef*densx); // proportional to the number of grid points per pixel
    *deltaJ = (int)(coef*densy);
    if (*deltaI < 1)
        *deltaI = 1;
    if (*deltaJ < 1)
        *deltaJ = 1;
}
//-----------------------------------------------------------------
bool GriddedPlotter::analyseVisibleGridDensity 
        (const Projection *proj, GriddedRecord *rec, int dl) const
{
    double lon, lat;
    int px,py, px1, py1;

    rec->getXY(0, 0, &lon , &lat);
    proj->map2screen(lon, lat, &px,&py);
    rec->getXY(1, 0, &lon , &lat);
    proj->map2screen(lon, lat, &px1, &py1);
    if (abs(px -px1) < dl)
        return false;
    rec->getXY(0, 0, &lon , &lat);
    proj->map2screen(lon, lat, &px,&py);
    rec->getXY(0, 1, &lon , &lat);
    proj->map2screen(lon, lat, &px1, &py1);
    if (abs(py -py1) < dl)
        return false;

    return true;
}

//======================================================================
void GriddedPlotter::draw_DATA_Labels (
                DataCode dtc, 
                const QFont 	&labelsFont,
                const QColor   &labelsColor,
                QString  (formatLabelFunction) (float v, bool withUnit),
                QPainter &pnt, const Projection *proj)
{
    GriddedReader *reader = getReader();
    if (reader == nullptr)
        return;

    GriddedRecord *rec = reader->getRecord (dtc, currentDate);
    if (rec == nullptr)
        return;

    QFontMetrics fmet (labelsFont);
    pnt.setFont (labelsFont);
    pnt.setPen  (labelsColor);

    double lon, lat, v;
    int i, j, dimin, djmin;
    dimin = 50;
    djmin = 30;
    for (j=0; j<proj->getH(); j+= djmin) {
        for (i=0; i<proj->getW(); i+= dimin) {
            proj->screen2map(i,j, &lon, &lat);
            v = rec->getInterpolatedValue (lon, lat, mustInterpolateValues);
            if (GribDataIsDef(v)) {
                QString strtemp = formatLabelFunction (v,false);
                pnt.drawText(i-fmet.horizontalAdvance("XXX")/2, j+fmet.ascent()/2, strtemp);
            }
        }
    } 
} 
//------------------------------------------------------------
void GriddedPlotter::draw_DATA_MinMax (
                        DataCode dtc, 
                        double   meanValue,
                        const QString  &minSymbol,
                        const QString  &maxSymbol,
                        const QFont 	 &labelsFont,
                        const QColor   &labelsColor,
                        QPainter &pnt, const Projection *proj)
{
    GriddedReader *reader = getReader();
    if (reader == nullptr)
        return;

    GriddedRecord *rec = reader->getRecord (dtc, currentDate);
    if (rec == nullptr)
        return;

    QFontMetrics fmet (labelsFont);
    pnt.setFont (labelsFont);
    pnt.setPen  (labelsColor);

    int i, j, Ni, Nj, pi,pj;
    double x, y, v;
    double q1savLv = 9999999.9;
    double q2savLv = 9999999.9;
    double q3savLv = 9999999.9;
    double q4savLv = 9999999.9;

    double q1savHv = 0.0;
    double q2savHv = 0.0;
    double q3savHv = 0.0;
    double q4savHv = 0.0;

    double q1savHx, q1savHy, q1savLx, q1savLy;
    double q2savHx, q2savHy, q2savLx, q2savLy;
    double q3savHx, q3savHy, q3savLx, q3savLy;
    double q4savHx, q4savHy, q4savLx, q4savLy;

    Ni = rec->getNi();
    Nj = rec->getNj();

    for (j=1; j<Nj-1; j++) {     // !!!! 1 to end-1
        for (i=1; i<Ni-1; i++) {
            v = rec->getValueOnRegularGrid (i, j );
            if ( v <= meanValue
                   && v < rec->getValueOnRegularGrid (i-1, j-1 )  // Minima local ?
                   && v < rec->getValueOnRegularGrid (i-1, j   )
                   && v < rec->getValueOnRegularGrid (i-1, j+1 )
                   && v < rec->getValueOnRegularGrid (i  , j-1 )
                   && v < rec->getValueOnRegularGrid (i  , j+1 )
                   && v < rec->getValueOnRegularGrid (i+1, j-1 )
                   && v < rec->getValueOnRegularGrid (i+1, j   )
                   && v < rec->getValueOnRegularGrid (i+1, j+1 )
            ) {
                rec->getXY(i, j, &x, &y);

                // in which quarter of the grid are we
                if (i <= Ni/2 && j <= Nj/2) {
                    // if we found a record low for the quarter - we save it
                    if (v < q1savLv) {
                        q1savLv = v;
                        q1savLx = x;
                        q1savLy = y;
                    }
                } else if (i <= Ni/2 && j > Nj/2) {
                    // if we found a record low for the quarter - we save it
                    if (v < q2savLv) {
                        q2savLv = v;
                        q2savLx = x;
                        q2savLy = y;
                    }
                } else if (i > Ni/2 && j <= Nj/2) {
                    // if we found a record low for the quarter - we save it
                    if (v < q3savLv) {
                        q3savLv = v;
                        q3savLx = x;
                        q3savLy = y;
                    }
                } else if (i > Ni/2 && j > Nj/2) {
                    // if we found a record low for the quarter - we save it
                    if (v < q4savLv) {
                        q4savLv = v;
                        q4savLx = x;
                        q4savLy = y;
                    }
                }

            }
            else if ( v > meanValue
                   && v > rec->getValueOnRegularGrid (i-1, j-1 )  // Maxima local ?
                   && v > rec->getValueOnRegularGrid (i-1, j   )
                   && v > rec->getValueOnRegularGrid (i-1, j+1 )
                   && v > rec->getValueOnRegularGrid (i  , j-1 )
                   && v > rec->getValueOnRegularGrid (i  , j+1 )
                   && v > rec->getValueOnRegularGrid (i+1, j-1 )
                   && v > rec->getValueOnRegularGrid (i+1, j   )
                   && v > rec->getValueOnRegularGrid (i+1, j+1 )
            ) {
                rec->getXY(i, j, &x, &y);

                // in which quarter of the grid are we
                if (i <= Ni/2 && j <= Nj/2) {
                    // if we found a record high for the quarter - we save it
                    if (v > q1savHv) {
                        q1savHv = v;
                        q1savHx = x;
                        q1savHy = y;
                    }
                } else if (i <= Ni/2 && j > Nj/2) {
                    // if we found a record high for the quarter - we save it
                    if (v > q2savHv) {
                        q2savHv = v;
                        q2savHx = x;
                        q2savHy = y;
                    }
                } else if (i > Ni/2 && j <= Nj/2) {
                    // if we found a record high for the quarter - we save it
                    if (v > q3savHv) {
                        q3savHv = v;
                        q3savHx = x;
                        q3savHy = y;
                    }
                } else if (i > Ni/2 && j > Nj/2) {
                    // if we found a record high for the quarter - we save it
                    if (v > q4savHv) {
                        q4savHv = v;
                        q4savHx = x;
                        q4savHy = y;
                    }
                }

            }
        }
    }
    // now display the maxima and minima for each quarter
    if (q1savLv < 9999999.9) {
        proj->map2screen(q1savLx, q1savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
        proj->map2screen(q1savLx-360.0,q1savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
    }
    if (q1savHv > 0.0) {
        proj->map2screen(q1savHx, q1savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
        proj->map2screen(q1savHx-360.0,q1savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
    }
    // next quarter
    if (q2savLv < 9999999.9) {
        proj->map2screen(q2savLx, q2savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
        proj->map2screen(q2savLx-360.0,q2savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
    }
    if (q2savHv > 0.0) {
        proj->map2screen(q2savHx, q2savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
        proj->map2screen(q2savHx-360.0,q2savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
    }
    // next quarter
    if (q3savLv < 9999999.9) {
        proj->map2screen(q3savLx, q3savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
        proj->map2screen(q3savLx-360.0,q3savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
    }
    if (q3savHv > 0.0) {
        proj->map2screen(q3savHx, q3savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
        proj->map2screen(q3savHx-360.0,q3savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
    }
    // last quarter
    if (q4savLv < 9999999.9) {
        proj->map2screen(q4savLx, q4savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
        proj->map2screen(q4savLx-360.0,q4savLy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('L')/2, pj+fmet.ascent()/2, minSymbol);;
    }
    if (q4savHv > 0.0) {
        proj->map2screen(q4savHx, q4savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
        proj->map2screen(q4savHx-360.0,q4savHy, &pi, &pj);
        pnt.drawText(pi-fmet.horizontalAdvance('H')/2, pj+fmet.ascent()/2, maxSymbol);
    }

 }

//------------------------------------------------------------
void GriddedPlotter::setCurrentDateClosestFromNow ()
{
    if (!isReaderOk())
        return;

    time_t date = getReader()->getClosestDateFromNow ();
    if (date > 0) {
        setCurrentDate (date);
    }
}
//------------------------------------------------------------
std::set<Altitude> GriddedPlotter::getAllAltitudes (int dataType) const
{
    std::set<Altitude> empty;
    if (!isReaderOk())
        return empty;

    return getReader()->getAllAltitudes (dataType);
}
//------------------------------------------------------------
std::set<DataCode> GriddedPlotter::getAllDataCode () const
{
    std::set<DataCode> empty;
    if (!isReaderOk())
        return empty;

    return getReader()->getAllDataCode ();
}
//------------------------------------------------------------
bool GriddedPlotter::hasWaveDataType (int dataType)  const
{ 
    if (! isReaderOk())
        return false;

    return getReader()->hasWaveDataType (dataType);
}

//-------------------------------------------------------------------------------
QRgb GriddedPlotter::colorForValue (const DataCode& dtc, double v,
                                    bool smooth)
{
    DataColors::setColorDataTypeFunction (dtc);
    return (this->*function_getColor) (v, smooth);
}
