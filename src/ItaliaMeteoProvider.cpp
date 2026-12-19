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

#include "ItaliaMeteoProvider.h"
#include "NoaaNomadsProvider.h"

#include <QDate>
#include <QDateTime>
#include <QSet>
#include <QTime>
#include <QTimeZone>

//---------------------------------------------------------------------------
ItaliaMeteoProvider::ItaliaMeteoProvider ()
{
}

QString ItaliaMeteoProvider::name () const
{
    return "ItaliaMeteo Open Data";
}

QStringList ItaliaMeteoProvider::supportedModels ()
{
    return QStringList () << "ICON-2I";
}

bool ItaliaMeteoProvider::supportsModel (const QString& model)
{
    return supportedModels ().contains (model);
}

//---------------------------------------------------------------------------
// ICON-2I runs 00/12 UTC and is normally published about 1 h 45 min to 2 h
// after the nominal run time. Keep a two-hour lag so "Last" never points at
// a run that the server has not finished publishing.
//---------------------------------------------------------------------------
QDateTime ItaliaMeteoProvider::resolveRun (const QString& requested)
{
    const QDateTime now = QDateTime::currentDateTimeUtc ();
    const QDateTime cutoff = now.addSecs (-2 * 3600);
    const QList<int> cycles = QList<int> () << 0 << 12;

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
    return QDateTime (cutoff.date (), QTime (cycles.first (), 0),
                      QTimeZone::utc ());
}

//---------------------------------------------------------------------------
// Translate the dialog's single-letter parameter alphabet to ICON-2I's
// upstream parameter directories. Letters with no upstream equivalent
// (snow/freezing-rain categories, reflectivity) are dropped.
//---------------------------------------------------------------------------
QList<ItaliaMeteoProvider::ParamSpec> ItaliaMeteoProvider::paramsFor (
        const GribRequestParams& p)
{
    QList<ParamSpec> out;
    const QStringList& a = p.atmParams;

    const auto add = [&out] (const QString& name, int levelHpa,
                             const QString& fileTag) {
        for (int i = 0; i < out.size (); i++) {
            if (out.at (i).name == name && out.at (i).levelHpa == levelHpa)
                return;
        }
        ParamSpec s;
        s.name = name;
        s.levelHpa = levelHpa;
        s.fileTag = fileTag;
        out << s;
    };

    // Surface / single-level fields.
    if (a.contains ("W")) {
        add ("U_10M", 0, "heightAboveGround-10");
        add ("V_10M", 0, "heightAboveGround-10");
    }
    if (a.contains ("P"))   add ("PMSL", 0, "meanSea-0");
    if (a.contains ("R"))   add ("TOT_PREC", 0, "surface-0");
    if (a.contains ("C"))   add ("CLCT", 0, "surface-0");
    if (a.contains ("T"))   add ("T_2M", 0, "heightAboveGround-2");
    if (a.contains ("H")) {
        add ("QV_2M", 0, "heightAboveGround-2");
        // ICON-2I only publishes specific humidity at 2 m, not relative
        // humidity; GribReader derives RH from T_2M + QV_2M, so the
        // temperature field is needed too (deduplicated if T is selected).
        add ("T_2M", 0, "heightAboveGround-2");
    }
    if (a.contains ("I"))   add ("HZEROCL", 0, "isothermZero-0");
    if (a.contains ("S"))   add ("H_SNOW", 0, "surface-0");
    if (a.contains ("c"))   add ("CAPE_ML", 0, "atmML-0");
    if (a.contains ("i"))   add ("CIN_ML", 0, "atmML-0");
    if (a.contains ("G"))   add ("VMAX_10M", 0, "heightAboveGround-10");

    // Pressure levels exposed by the dialog that ICON-2I actually publishes.
    QList<int> fullLevels;
    if (a.contains ("5")) fullLevels << 500;
    if (a.contains ("7")) fullLevels << 700;
    if (a.contains ("8")) fullLevels << 850;
    if (a.contains ("9")) fullLevels << 925;

    for (int i = 0; i < fullLevels.size (); i++) {
        const int hpa = fullLevels.at (i);
        const QString tag = QString ("isobaricInhPa-%1").arg (hpa);
        add ("T", hpa, tag);
        add ("U", hpa, tag);
        add ("V", hpa, tag);
        add ("RELHUM", hpa, tag);
        add ("FI", hpa, tag);
    }

    // Skew-T only consumes temperature and relative humidity. Request those
    // at every published level XyGrib can load, including 1000 hPa which has
    // no altitude checkbox in the dialog.
    if (a.contains ("skewt")) {
        const int skewLevels[] = { 1000, 925, 850, 700, 500 };
        for (size_t i = 0; i < sizeof (skewLevels) / sizeof (skewLevels[0]); i++) {
            const int hpa = skewLevels[i];
            const QString tag = QString ("isobaricInhPa-%1").arg (hpa);
            add ("T", hpa, tag);
            add ("RELHUM", hpa, tag);
        }
    }

    return out;
}

//---------------------------------------------------------------------------
QStringList ItaliaMeteoProvider::buildUrls (const GribRequestParams& p) const
{
    QStringList urls;
    if (! supportsModel (p.model))
        return urls;

    const QList<ParamSpec> params = paramsFor (p);
    if (params.isEmpty ())
        return urls;

    const QString stamp = resolveRun (p.cycle).toString ("yyyyMMddHH");
    const QString base = "https://meteohub.agenziaitaliameteo.it/nwp/"
                         "ICON-2I_SURFACE_PRESSURE_LEVELS/" + stamp + "/";

    QSet<QString> seen;
    for (int i = 0; i < params.size (); i++) {
        const ParamSpec& s = params.at (i);
        const QString url = base + s.name + "/"
                "ICON_2I_SURFACE_PRESSURE_LEVELS_" + stamp + "_"
                + s.fileTag + ".grib";
        if (seen.contains (url))
            continue;
        seen.insert (url);
        urls << url;
    }
    return urls;
}

//---------------------------------------------------------------------------
QString ItaliaMeteoProvider::suggestedFileName (const GribRequestParams& p) const
{
    const QString stamp = QDateTime::currentDateTimeUtc ().toString ("yyyyMMdd_hh");
    QString tag = p.model;
    if (p.waveModel != "None" && p.waveModel != "")
        tag += "_" + p.waveModel;
    tag.replace (" ", "_");
    return QString ("%1_%2_%3d.grb").arg (tag).arg (stamp).arg (p.days);
}

//---------------------------------------------------------------------------
QString ItaliaMeteoProvider::waveModelFor (const GribRequestParams& p) const
{
    if (p.waveModel != "None" && p.waveModel != ""
        && NoaaNomadsProvider::supportedWaveModels ().contains (p.waveModel))
        return p.waveModel;
    return QString ();
}
