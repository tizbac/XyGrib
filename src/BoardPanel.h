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

#ifndef BOARDTOOLBAR_H
#define BOARDTOOLBAR_H

#include <QApplication>
#include <QToolBar>
#include <QScrollBar>
#include <QScrollArea>
#include <QLabel>
#include <QHBoxLayout>
#include <QAction>
#include <QToolButton>
#include <QMenu>
#include <QDockWidget>

#include "DataPointInfo.h"
#include "Util.h"


//----------------------------------------------------------
class BoardPanelCell : public QFrame
{
    public:
        BoardPanelCell (QWidget *parent, QLayout *lay);

        // User preference from the context menu: whether the row is enabled
        // at all. isVisible() keeps reporting that preference so the update
        // code still fills a row when the user enables it again.
        void setVisible (bool b) {enabled=b; updateVisibility ();}
        bool isVisible ()        {return enabled;}

        // Whether the current point/file actually has data for this row.
        // An enabled row with no data collapses instead of leaving an empty
        // box in the left panel; it reappears as soon as data is available.
        void setContentVisible (bool b) {hasContent=b; updateVisibility ();}

    private:
        void updateVisibility () { QFrame::setVisible (enabled && hasContent); }
        bool enabled = true;
        bool hasContent = true;
};

//----------------------------------------------------------
class BoardPanel : public QDockWidget
{ Q_OBJECT
    public:
        BoardPanel(QWidget *parent);
        
        void showDataPointInfo (const DataPointInfo &pf, const Altitude &windAlt);
        void showPosition (double x, double y);
        void clearPosition ();
        void updateLabelsSizes ();

    public slots:
        void actionTriggered (bool b);
        
    //------------------------------------------------------------------------
    private:        
        void     createInterface ();
        void     addWidget (QWidget *widget);
        
        void mouseReleaseEvent (QMouseEvent *);
        void createMenuPopup ();
        void addAction (const QString& title,	const QString& settingName, 
                            BoardPanelCell *cell);
        
        QHash <QAction*,QString>  hashActionSettingName;
        QHash <QAction*,BoardPanelCell*>  hashActionBoardPanelCell;
        
        QHBoxLayout * newQHBoxLayout ();
        QVBoxLayout * newQVBoxLayout ();
        
        QWidget    *mainFrame;
        QVBoxLayout *mainFrameLay;
        QScrollArea *scrollarea;
        
        BoardPanelCell *cellPosition;
        BoardPanelCell *cellWind;
        BoardPanelCell *cellCurrent;
        BoardPanelCell *cellGust;
        BoardPanelCell *cellPressure;
        BoardPanelCell *cellTemp;
        BoardPanelCell *cellDewPoint;
        BoardPanelCell *cellTempMinMax;
        BoardPanelCell *cellRain;
        BoardPanelCell *cellClouds;
        BoardPanelCell *cellHumidRel;
        BoardPanelCell *cellIsotherm0;
        BoardPanelCell *cellSnowDepth;
        BoardPanelCell *cellCAPECIN;
        // added by david
        BoardPanelCell *cellReflect;
        BoardPanelCell *cellAltitude;

        BoardPanelCell *cellWaterTemp;
        BoardPanelCell *cellWaves;

        QMenu    *menuPopup;
        
        QLabel     lbLon;
        QLabel     lbLat;
        QLabel     lbPres;
        QLabel     lbTemp;
        QLabel     lbTempMin;
        QLabel     lbTempMax;
        QLabel     lbWindDir;
        QLabel     lbWindBf;
        QLabel     lbWindSpeed;
        QLabel     lbCurrentDir;
        QLabel     lbCurrentSpeed;
        QLabel     lbRain;
        QLabel     lbCloud;
        QLabel     lbHumid;
        QLabel     lbDewPoint;
        QLabel     lbIsotherm0HGT;
        QLabel     lbSnowDepth;
        QLabel     lbSnowCateg;
        QLabel     lbCAPEsfc;
        QLabel     lbCINsfc;
        // added by david
        QLabel     lbReflect;
        QLabel     lbGUSTsfc;
        
        QLabel     lbWindTitle;
        QLabel     lbTempTitle;
        QLabel     lbAltTitle;
        QLabel     lb925;
        QLabel     lb850;
        QLabel     lb700;
        QLabel     lb600;
        QLabel     lb500;
        QLabel     lb400;
        QLabel     lb300;	
        QLabel     lb200;	
        
        QLabel     lbWaterTemp;
        QLabel     lbWaves_sig;	
        QLabel     lbWaves_max;	
        QLabel     lbWaves_swl;	
        QLabel     lbWaves_wnd;	
        QLabel     lbWaves_pri;	
        QLabel     lbWaves_sec;	
        //QLabel     lbWaves_pek;	
        QLabel     lbWaves_wcap;	
        
        QString  formatWave (const QString &title, float ht, float dir, float per);
        Altitude lastDefinedTempAltitude;
};

#endif
