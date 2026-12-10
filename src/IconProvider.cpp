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

#include "IconProvider.h"
#include "NoaaNomadsProvider.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QTime>
#include <QTimeZone>

//---------------------------------------------------------------------------
QStringList IconProvider::supportedModels ()
{
    return QStringList () << "ICON" << "ICON-EU" << "ICON-D2";
}

bool IconProvider::supportsModel (const QString& model)
{
    return supportedModels ().contains (model);
}

//---------------------------------------------------------------------------
// The atmosphere side only; wave overlays are resolved separately by the
// dispatcher (NOMADS for WW3/GWAM, DwdWaveProvider for EWAM/CWAM).
//---------------------------------------------------------------------------
bool IconProvider::supports (const QString& model, const QString& waveModel)
{
    if (! supportsModel (model))
        return false;
    if (waveModel != "None" && waveModel != ""
        && ! NoaaNomadsProvider::supportedWaveModels ().contains (waveModel))
        return false;
    return true;
}

IconProvider::IconProvider ()
{
}

QString IconProvider::name () const
{
    return QString ("DWD Open Data");
}

QString IconProvider::modelDir (const QString& model)
{
    if (model == "ICON-EU")
        return "icon-eu";
    if (model == "ICON-D2")
        return "icon-d2";
    return "icon";
}

int IconProvider::modelLagHours (const QString& model)
{
    // ICON/ICON-EU: published with a 3-4 h delay. ICON-D2 runs every three
    // hours and its fields appear sooner (the 00Z CLAT was observable ~2 h
    // after run time); keep a small margin.
    return (model == "ICON-D2") ? 3 : 4;
}

QList<int> IconProvider::modelCycles (const QString& model)
{
    if (model == "ICON-D2")
        // D2 runs every three hours.
        return QList<int> () << 0 << 3 << 6 << 9 << 12 << 15 << 18 << 21;
    return QList<int> () << 0 << 6 << 12 << 18;
}

//---------------------------------------------------------------------------
// Pick the newest run that should already be published. ICON is UTC; an
// explicit cycle from the dialog is honoured only if it is old enough to
// exist, otherwise the equivalent run from the previous day is used.
//---------------------------------------------------------------------------
QDateTime IconProvider::resolveRun (const QString& requested,
                                    const QString& model)
{
    const QDateTime now = QDateTime::currentDateTimeUtc ();
    const QDateTime cutoff = now.addSecs (-3600 * modelLagHours (model));
    const QList<int> cycles = modelCycles (model);

    int want = -1;
    if (requested != "last" && requested != "" && requested != "0") {
        bool ok = false;
        const int v = requested.toInt (&ok);
        if (ok)
            want = v;
    }

    // Walk backwards a few days. For "last" this returns the most recent run;
    // for an explicit cycle it returns the most recent day on which that run
    // is already available.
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
// Translate the dialog's single-letter parameter alphabet to DWD v1 names.
// Letters with no v1 equivalent (0C isotherm, categorical snow/freezing rain,
// CIN, reflectivity) are deliberately dropped rather than producing 404s.
//---------------------------------------------------------------------------
QList<IconProvider::ParamSpec> IconProvider::paramsFor (const GribRequestParams& p)
{
    QList<ParamSpec> out;
    const QStringList& a = p.atmParams;

    const auto add = [&out] (const QString& name, int levelPa) {
        for (int i = 0; i < out.size (); i++) {
            if (out.at (i).name == name && out.at (i).levelPa == levelPa)
                return;
        }
        ParamSpec s;
        s.name = name;
        s.levelPa = levelPa;
        out << s;
    };

    if (a.contains ("W")) { add ("U_10M", 0); add ("V_10M", 0); }
    if (a.contains ("P"))   add ("PMSL", 0);
    if (a.contains ("R"))   add ("TOT_PREC", 0);
    if (a.contains ("C"))   add ("CLCT", 0);
    if (a.contains ("T"))   add ("T_2M", 0);
    if (a.contains ("H"))   add ("RELHUM_2M", 0);
    if (a.contains ("S"))   add ("H_SNOW", 0);
    if (a.contains ("c"))   add ("CAPE_ML", 0);
    if (a.contains ("G"))   add ("VMAX_10M", 0);

    static const struct { const char* code; int pa; } levels[] = {
        { "2", 20000 }, { "3", 30000 }, { "4", 40000 }, { "5", 50000 },
        { "6", 60000 }, { "7", 70000 }, { "8", 85000 }, { "9", 92500 },
    };

    QList<int> wantedLevels;
    for (size_t i = 0; i < sizeof (levels) / sizeof (levels[0]); i++) {
        if (a.contains (levels[i].code))
            wantedLevels << levels[i].pa;
    }
    if (a.contains ("skewt") && wantedLevels.isEmpty ()) {
        for (size_t i = 0; i < sizeof (levels) / sizeof (levels[0]); i++)
            wantedLevels << levels[i].pa;
    }

    for (int i = 0; i < wantedLevels.size (); i++) {
        const int pa = wantedLevels.at (i);
        add ("T", pa);
        add ("U", pa);
        add ("V", pa);
        add ("RELHUM", pa);
        add ("FI", pa);
    }

    return out;
}

//---------------------------------------------------------------------------
QStringList IconProvider::buildUrls (const GribRequestParams& p) const
{
    QStringList urls;
    if (! supportsModel (p.model))
        return urls;

    const QList<ParamSpec> params = paramsFor (p);
    if (params.isEmpty ())
        return urls;

    const QDateTime runDt = resolveRun (p.cycle, p.model);
    const QString run = runDt.toString ("yyyy-MM-dd'T'HH:mm")
                            .replace (":", "%3A");
    const QString base = "https://opendata.dwd.de/weather/nwp/v1/m/"
                         + modelDir (p.model) + "/p/";

    // The coordinate fields describe the native grid for every step, so one
    // pair at PT000 is enough and is prepended for the reader.
    urls << base + "CLAT/r/" + run + "/s/PT000H00M.grib2";
    urls << base + "CLON/r/" + run + "/s/PT000H00M.grib2";

    // Honor the requested horizon exactly; do not impose an artificial cap.
    // Fields that the run does not publish simply return 404 and are skipped.
    const int maxHour = p.days * 24;
    int step = (p.interval > 0) ? p.interval : 3;
    if (step <= 0)
        step = 3;

    for (int h = 0; h <= maxHour; h += step) {
        const QString stamp = QString ("PT%1H%2M")
                                  .arg (h, 3, 10, QChar ('0'))
                                  .arg (0, 2, 10, QChar ('0'));
        for (int k = 0; k < params.size (); k++) {
            const ParamSpec& s = params.at (k);
            // The global model has no VMAX_10M analysis field; its gust
            // series starts at +1h.  Skip PT000 so the whole download is not
            // aborted by one 404.
            if (p.model == "ICON" && s.name == "VMAX_10M" && h == 0)
                continue;
            QString u = base + s.name + "/";
            if (s.levelPa > 0)
                u += QString ("lvt1/100/lv1/%1/").arg (s.levelPa);
            u += "r/" + run + "/s/" + stamp + ".grib2";
            urls << u;
        }
    }

    return urls;
}

//---------------------------------------------------------------------------
QString IconProvider::suggestedFileName (const GribRequestParams& p) const
{
    const QString stamp = QDateTime::currentDateTimeUtc ().toString ("yyyyMMdd_hh");
    QString tag = p.model;
    if (p.waveModel != "None" && p.waveModel != "")
        tag += "_" + p.waveModel;
    tag.replace (" ", "_");
    return QString ("%1_%2_%3d.grb").arg (tag).arg (stamp).arg (p.days);
}

//---------------------------------------------------------------------------
QString IconProvider::waveModelFor (const GribRequestParams& p) const
{
    if (p.waveModel != "None" && p.waveModel != ""
        && NoaaNomadsProvider::supportedWaveModels ().contains (p.waveModel))
        return p.waveModel;
    return QString ();
}
