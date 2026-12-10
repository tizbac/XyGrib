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

#ifndef DWDWAVEPROVIDER_H
#define DWDWAVEPROVIDER_H

#include "GribProvider.h"

#include <QDateTime>
#include <QList>

//---------------------------------------------------------------------------
// Fetches the DWD open-data wave models (EWAM, CWAM) straight from
// opendata.dwd.de/weather/maritime/wave_models/.
//
// DWD publishes its wave models as one bzip2-compressed GRIB2 file per
// parameter, forecast step and run:
//
//   URL shape (DWD wave_models):
//     https://opendata.dwd.de/weather/maritime/wave_models/<model>/grib/<HH>/
//         <param>/<MODEL>_<PARAM>_<YYYYMMDDHH>_<VVV>.grib2.bz2
//
// EWAM (Europe, 0.05x0.1 deg) and CWAM (German Bight, ~900 m) run 00/12Z
// with hourly steps to +78 h. GWAM (global, 0.25 deg) is deliberately NOT
// served here: the existing NOAA NOMADS route (filter_gwam.pl) already
// covers it, and that path is verified working.
//
// The reader recognises these files natively (centre 78, local model ids
// 199/202/203), so no grid resampling is needed - unlike ICON, the wave
// models run on regular lat/lon grids.
//---------------------------------------------------------------------------
class DwdWaveProvider : public GribProvider
{
    public:
        DwdWaveProvider ();

        QString name () const override;
        QStringList buildUrls (const GribRequestParams& p) const override;
        QString suggestedFileName (const GribRequestParams& p) const override;
        QString waveModelFor (const GribRequestParams& p) const override;
        // Native unstructured grid / global index files: the upstream
        // product cannot be subset server-side, so a requested area is
        // ignored and the whole domain is delivered.
        bool supportsCrop () const override {return false;}

        static QStringList supportedWaveModels ();
        static bool supportsWaveModel (const QString& waveModel);

    private:
        static QString modelDir (const QString& waveModel);
        static int     modelLagHours ();
        static QList<int> modelCycles ();
        static QDateTime resolveRun (const QString& requested);
        static QStringList waveParamsFor (const GribRequestParams& p);
};

#endif // DWDWAVEPROVIDER_H