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

#ifndef GRIBPROVIDER_H
#define GRIBPROVIDER_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

//---------------------------------------------------------------------------
// One unit of download work: fetch [begin, end] (inclusive byte offsets) of
// a URL, or the whole resource when begin < 0. Providers whose upstream
// files pack far more than the request needs (ECMWF open data serves one
// ~100 MB file per step holding every public parameter) describe those
// files with small "index" files instead: buildIndexUrls() returns the
// descriptors, and expandIndex() turns each descriptor body into the
// byte-range tasks that are actually worth downloading.
//---------------------------------------------------------------------------
struct GribRangeTask
{
    QString url;
    qint64  begin = -1;
    qint64  end   = -1;
};

//---------------------------------------------------------------------------
// What the user asked the download dialog for, translated out of the widget
// layer into plain values. One of these is built per download request and
// handed to a provider, which turns it into upstream URLs.
//---------------------------------------------------------------------------
struct GribRequestParams
{
    QString model;          // "GFS", "NAM CONUS", "None", ...
    QString waveModel;      // "WW3", "EWAM", "CWAM", "None"
    QString cycle;          // "last", or "00"/"06"/"12"/"18"

    float   x0 = -180.0f;   // west
    float   y0 = -90.0f;    // south
    float   x1 = 180.0f;    // east
    float   y1 = 90.0f;     // north
    float   resolution = 0.25f;

    int     interval = 3;   // hours between forecast steps
    int     days = 1;       // forecast horizon

    // Atmospheric parameters, in the legacy single-letter alphabet used by
    // the download dialog (see FileLoaderGRIB::getGribFile).
    QStringList atmParams;
    // Wave parameters: "s" (significant height), "H"/"D"/"P" (swell
    // height/direction/period), "h"/"d"/"p" (wind wave height/direction/period).
    QStringList waveParams;
};

//---------------------------------------------------------------------------
// A provider fetches weather data straight from an upstream source that does
// the spatial/parameter cropping server-side, so the client does not need a
// broker. Providers return the list of URLs to fetch; FileLoaderGRIB fetches
// them and concatenates the results.
//
// Concatenation is valid because a GRIB2 file is just a sequence of
// self-contained messages, and the reader already handles multi-message files.
//---------------------------------------------------------------------------
class GribProvider
{
    public:
        virtual ~GribProvider() {}

        // Human-readable name, for messages and diagnostics.
        virtual QString name () const = 0;

        // Build the list of URLs for this request, one per forecast step.
        // Empty list means "this request cannot be served".
        virtual QStringList buildUrls (const GribRequestParams& p) const = 0;

        // Suggested file name for the saved GRIB.
        virtual QString suggestedFileName (const GribRequestParams& p) const = 0;

        // Can this provider subset the request to the requested area?
        // Providers serving native unstructured grids or global index files
        // cannot crop server-side and deliver the whole domain; the dialog
        // says so instead of silently downloading more than asked.
        virtual bool supportsCrop () const {return true;}

        // Which wave model, if any, this provider can supply for p.model.
        // Empty means the request has no wave component.
        virtual QString waveModelFor (const GribRequestParams& p) const = 0;

        // Index-based providers (see GribRangeTask) override these two.
        // buildIndexUrls returns the small descriptor files to fetch before
        // the real download; expandIndex turns one descriptor body into the
        // byte-range tasks. Defaults mean "plain whole-file provider".
        virtual QStringList buildIndexUrls (const GribRequestParams& p) const
        { Q_UNUSED (p); return QStringList (); }

        virtual QList<GribRangeTask> expandIndex (const QString& indexUrl,
                const QByteArray& indexBody,
                const GribRequestParams& p) const
        {
            Q_UNUSED (indexUrl); Q_UNUSED (indexBody); Q_UNUSED (p);
            return QList<GribRangeTask> ();
        }

        // Optional human-readable explanation of why this provider cannot
        // serve the request (e.g. missing credentials). The loader appends
        // it to its error when the provider comes back empty.
        virtual QString unavailableReason (const GribRequestParams& p) const
        { Q_UNUSED (p); return QString (); }

    protected:
        // Shared helper: is this provider able to serve (model, waveModel)?
        static bool isKnownModel (const QString& model, const QStringList& known)
        {
            return known.contains (model);
        }
};

#endif
