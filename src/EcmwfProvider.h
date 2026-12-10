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

#ifndef ECMWFPROVIDER_H
#define ECMWFPROVIDER_H

#include "GribProvider.h"

#include <QDateTime>
#include <QList>

//---------------------------------------------------------------------------
// Fetches ECMWF IFS straight from the ECMWF "open data" archive
// (data.ecmwf.int/forecasts), which is free and needs no account.
//
// The archive holds one file per (run, forecast step) with EVERY public
// parameter packed inside - roughly 100 MB at 0.25 deg. Downloading whole
// files would be wasteful, so each file has a small text ".index" companion
// (one JSON record per field, with byte _offset/_length). The provider
// therefore works in two phases (see GribRangeTask):
//
//   1. buildIndexUrls()  - one .index URL per requested forecast step
//   2. expandIndex()     - parse the index and emit byte-range tasks for
//                          exactly the fields the dialog asked for
//
// URL shapes:
//   https://data.ecmwf.int/forecasts/<yyyymmdd>/<HH>z/ifs/0p25/oper/
//       <yyyymmddHH>0000-<step>h-oper-fc.grib2|.index
//
// Runs are 00/06/12/18Z. 00/12Z publish 3-hourly steps to +144 h then
// 6-hourly to +360 h; 06/18Z stop at +144 h. Steps beyond a run's range
// 404 and are skipped by the loader. Data are CCSDS-packed (GRIB2
// template 5.42) and use ECMWF local parameter codes - both are handled
// downstream (g2clib aecunpack, Grib2Record centre-98 mappings).
//---------------------------------------------------------------------------
class EcmwfProvider : public GribProvider
{
    public:
        EcmwfProvider ();

        QString name () const override;
        QStringList buildUrls (const GribRequestParams& p) const override;
        QString suggestedFileName (const GribRequestParams& p) const override;
        QString waveModelFor (const GribRequestParams& p) const override;
        // Native unstructured grid / global index files: the upstream
        // product cannot be subset server-side, so a requested area is
        // ignored and the whole domain is delivered.
        bool supportsCrop () const override {return false;}

        QStringList buildIndexUrls (const GribRequestParams& p) const override;
        QList<GribRangeTask> expandIndex (const QString& indexUrl,
                const QByteArray& indexBody,
                const GribRequestParams& p) const override;

        static QStringList supportedModels ();
        static bool supportsModel (const QString& model);

    private:
        struct Field
        {
            QString param;     // index/MARS short name, e.g. "10u"
            QString levtype;   // "sfc" or "pl"
            QString levelist;  // hPa as string, "" for surface
        };

        static int     modelLagHours ();
        static QList<int> modelCycles ();
        static QDateTime resolveRun (const QString& requested);
        static QList<Field> fieldsFor (const GribRequestParams& p);
};

#endif // ECMWFPROVIDER_H