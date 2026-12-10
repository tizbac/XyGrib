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

#include "DwdWaveProvider.h"

#include <QDate>
#include <QTime>
#include <QTimeZone>

//---------------------------------------------------------------------------
// DWD's wave models are published twice daily (00/12Z) and are complete
// roughly four hours after the nominal run time, mirroring the ICON
// atmosphere lag. Steps beyond a run's published range are not capped
// here: they simply return 404 and FileLoaderGRIB skips them.
//---------------------------------------------------------------------------
DwdWaveProvider::DwdWaveProvider ()
{
}

//---------------------------------------------------------------------------
QString DwdWaveProvider::name () const
{
    return "DWD Open Data (waves)";
}

//---------------------------------------------------------------------------
QStringList DwdWaveProvider::supportedWaveModels ()
{
    return QStringList () << "EWAM" << "CWAM";
}

//---------------------------------------------------------------------------
bool DwdWaveProvider::supportsWaveModel (const QString& waveModel)
{
    return supportedWaveModels ().contains (waveModel);
}

//---------------------------------------------------------------------------
QString DwdWaveProvider::modelDir (const QString& waveModel)
{
    return (waveModel == "CWAM") ? "cwam" : "ewam";
}

//---------------------------------------------------------------------------
int DwdWaveProvider::modelLagHours ()
{
    return 4;
}

//---------------------------------------------------------------------------
QList<int> DwdWaveProvider::modelCycles ()
{
    return QList<int> () << 0 << 12;
}

//---------------------------------------------------------------------------
// Pick the newest run that should already be published, walking back a few
// days. An explicit cycle from the dialog is honoured only if it is old
// enough to exist, otherwise the equivalent run from the previous day is
// used. Same idiom as IconProvider::resolveRun.
//---------------------------------------------------------------------------
QDateTime DwdWaveProvider::resolveRun (const QString& requested)
{
    const QDateTime now = QDateTime::currentDateTimeUtc ();
    const QDateTime cutoff = now.addSecs (-3600 * modelLagHours ());
    const QList<int> cycles = modelCycles ();

    int want = -1;
    if (requested != "last" && requested != "" && requested != "0") {
        bool ok = false;
        const int v = requested.toInt (&ok);
        if (ok)
            want = v;
    }

    for (int back = 0; back < 3; back++) {
        const QDate day = cutoff.date ().addDays (-back);
        for (int k = cycles.size () - 1; k >= 0; k--) {
            const int h = cycles.at (k);
            if (want >= 0 && h != want)
                continue;
            const QDateTime run (day, QTime (h, 0), QTimeZone::utc ());
            if (run <= cutoff)
                return run;
        }
    }

    // Fallback: oldest cycle of the cutoff day.
    const QDateTime fallback (cutoff.date (), QTime (cycles.first (), 0),
                              QTimeZone::utc ());
    return fallback;
}

//---------------------------------------------------------------------------
// Translate the dialog's wave-parameter alphabet to DWD short names:
//   s        significant wave height of the total sea state
//   H / D / P   swell: height / mean direction / peak period
//   h / d / p   wind sea: height / mean direction / peak period
// DWD splits the total spectrum into wind-sea and swell partitions, so the
// plain "s" request maps to SWH plus the total-spectrum mean direction and
// energy period (MWD / TM10) to give the board panel something to show.
//---------------------------------------------------------------------------
QStringList DwdWaveProvider::waveParamsFor (const GribRequestParams& p)
{
    QStringList out;
    const QStringList& w = p.waveParams;
    auto add = [&out] (const QString& name) {
        if (! out.contains (name))
            out << name;
    };

    if (w.contains ("s")) {
        add ("SWH");
        add ("MWD");
        add ("TM10");
    }
    if (w.contains ("H")) add ("SHTS");
    if (w.contains ("D")) add ("MDTS");
    if (w.contains ("P")) add ("PPTS");
    if (w.contains ("h")) add ("SHWW");
    if (w.contains ("d")) add ("MDWW");
    if (w.contains ("p")) add ("PPWW");
    return out;
}

//---------------------------------------------------------------------------
QStringList DwdWaveProvider::buildUrls (const GribRequestParams& p) const
{
    QStringList urls;
    if (! supportsWaveModel (p.waveModel))
        return urls;

    const QStringList params = waveParamsFor (p);
    if (params.isEmpty ())
        return urls;

    const QDateTime runDt = resolveRun (p.cycle);
    const QString runStamp = runDt.toString ("yyyyMMddHH");
    const QString runHour = runDt.toString ("HH");
    const QString dir = modelDir (p.waveModel);
    const QString model = dir.toUpper ();
    const QString base = "https://opendata.dwd.de/weather/maritime/wave_models/"
                         + dir + "/grib/" + runHour + "/";

    // Honor the requested horizon exactly; EWAM/CWAM publish hourly to +78 h
    // and CWAM/EWAM steps beyond that return 404 and are skipped.
    const int maxHour = p.days * 24;
    int step = (p.interval > 0) ? p.interval : 1;
    if (step <= 0)
        step = 1;

    for (int h = 0; h <= maxHour; h += step) {
        const QString stepTag = QString ("%1").arg (h, 3, 10, QChar ('0'));
        for (int k = 0; k < params.size (); k++) {
            const QString& param = params.at (k);
            const QString paramDir = param.toLower ();
            urls << base + paramDir + "/"
                    + model + "_" + param + "_" + runStamp + "_" + stepTag
                    + ".grib2.bz2";
        }
    }

    return urls;
}

//---------------------------------------------------------------------------
QString DwdWaveProvider::suggestedFileName (const GribRequestParams& p) const
{
    const QDateTime runDt = resolveRun (p.cycle);
    const QString stamp = runDt.toString ("yyyyMMdd_hh");
    return QString ("%1_%2_%3d.grb")
            .arg (p.waveModel)
            .arg (stamp)
            .arg (p.days);
}

//---------------------------------------------------------------------------
QString DwdWaveProvider::waveModelFor (const GribRequestParams& p) const
{
    if (p.waveModel != "None" && p.waveModel != ""
        && supportsWaveModel (p.waveModel))
        return p.waveModel;
    return QString ();
}