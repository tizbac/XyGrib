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

#ifndef ICONPROVIDER_H
#define ICONPROVIDER_H

#include "GribProvider.h"

#include <QDateTime>
#include <QList>

//---------------------------------------------------------------------------
// Fetches ICON (global), ICON-EU and ICON-D2 straight from the DWD
// open-data server.
//
// The old DWD regular-lat/lon trees were retired; the current free source is
// the "v1" native-icosahedral distribution, which has one URL per parameter,
// level and forecast step. The matching latitude/longitude fields (CLAT/CLON)
// are fetched once and prepended, so GribReader can resample the whole set
// onto a regular grid.
//
// URL shape (DWD v1):
//   https://opendata.dwd.de/weather/nwp/v1/m/<model>/p/<PARAM>/
//       [lvt1/<type>/lv1/<value>/]r/<YYYY-MM-DDTHH:MM>/s/PT<HHH>H<MM>M.grib2
//
// ICON global and ICON-EU run 00/06/12/18Z and are published roughly four
// hours after the nominal run time; ICON-D2 runs every three hours and shows
// up sooner (three hours of lag allowed). No artificial horizon cap is
// applied: the requested range is used as-is and unavailable steps are
// skipped on 404.
//---------------------------------------------------------------------------
class IconProvider : public GribProvider
{
    public:
        IconProvider ();

        QString name () const override;
        QStringList buildUrls (const GribRequestParams& p) const override;
        QString suggestedFileName (const GribRequestParams& p) const override;
        QString waveModelFor (const GribRequestParams& p) const override;
        // Native unstructured grid / global index files: the upstream
        // product cannot be subset server-side, so a requested area is
        // ignored and the whole domain is delivered.
        bool supportsCrop () const override {return false;}

        static QStringList supportedModels ();
        static bool supportsModel (const QString& model);
        // Atmospheric ICON plus an optional wave component from NOAA.
        static bool supports (const QString& model, const QString& waveModel);

    private:
        struct ParamSpec
        {
            QString name;   // DWD v1 parameter name, e.g. "T_2M"
            int     levelPa; // pressure level in Pa, 0 for a surface field
        };

        static QString modelDir (const QString& model);
        static int     modelLagHours (const QString& model);
        static QList<int> modelCycles (const QString& model);
        static QDateTime resolveRun (const QString& requested,
                                     const QString& model);
        static QList<ParamSpec> paramsFor (const GribRequestParams& p);
};

#endif // ICONPROVIDER_H
