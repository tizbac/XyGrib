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

#include "EcmwfProvider.h"

#include <QDate>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTime>
#include <QTimeZone>

//---------------------------------------------------------------------------
// IFS open data is published with a few hours' delay after the nominal run
// time; five hours is a safe lag for all four cycles. Steps beyond a run's
// published range are not capped here - they 404 and the loader skips them.
//---------------------------------------------------------------------------
EcmwfProvider::EcmwfProvider ()
{
}

//---------------------------------------------------------------------------
QString EcmwfProvider::name () const
{
    return "ECMWF Open Data";
}

//---------------------------------------------------------------------------
QStringList EcmwfProvider::supportedModels ()
{
    return QStringList () << "ECMWF";
}

//---------------------------------------------------------------------------
bool EcmwfProvider::supportsModel (const QString& model)
{
    return supportedModels ().contains (model);
}

//---------------------------------------------------------------------------
int EcmwfProvider::modelLagHours ()
{
    return 5;
}

//---------------------------------------------------------------------------
QList<int> EcmwfProvider::modelCycles ()
{
    return QList<int> () << 0 << 6 << 12 << 18;
}

//---------------------------------------------------------------------------
// Same idiom as IconProvider::resolveRun: newest run old enough to exist,
// honouring an explicit cycle only if it is published by now.
//---------------------------------------------------------------------------
QDateTime EcmwfProvider::resolveRun (const QString& requested)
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

    const QDateTime fallback (cutoff.date (), QTime (cycles.first (), 0),
                              QTimeZone::utc ());
    return fallback;
}

//---------------------------------------------------------------------------
// The dialog's single-letter alphabet to ECMWF open-data field names.
// Names verified against the live .index files (2026-12): surface
// 10u/10v/10fg/msl/tp/tcc/2t/2d/sd/mucape, pressure levels z/t/u/v/r.
// Letters without an open-data equivalent (0 degC isotherm, categorical
// snow/freezing rain, CIN, reflectivity) are dropped, not 404-ed.
// The 3-hourly min/max 2 m temperature fields are deliberately NOT mapped:
// they arrive as plain (0,0) temperature records and would collide with 2t.
//---------------------------------------------------------------------------
QList<EcmwfProvider::Field> EcmwfProvider::fieldsFor (const GribRequestParams& p)
{
    QList<Field> out;
    auto add = [&out] (const QString& param, const QString& levtype,
                       const QString& levelist = QString ()) {
        Field f; f.param = param; f.levtype = levtype; f.levelist = levelist;
        for (int i = 0; i < out.size (); i++) {
            if (out.at (i).param == f.param && out.at (i).levtype == f.levtype
                && out.at (i).levelist == f.levelist)
                return;
        }
        out << f;
    };

    const QStringList& a = p.atmParams;
    if (a.contains ("W")) { add ("10u", "sfc"); add ("10v", "sfc"); }
    if (a.contains ("G"))      add ("10fg",  "sfc");
    if (a.contains ("P"))      add ("msl",   "sfc");
    if (a.contains ("R"))      add ("tp",    "sfc");
    if (a.contains ("C"))      add ("tcc",   "sfc");
    if (a.contains ("T"))      add ("2t",    "sfc");
    if (a.contains ("H"))      add ("2d",    "sfc");
    if (a.contains ("S"))      add ("sd",    "sfc");
    if (a.contains ("c"))      add ("mucape","sfc");

    // Isobaric levels: the dialog letters 2..9 mean 200..925 hPa.
    // skew-T ("skewt") forces the full level set, like the other providers.
    static const char* const levelParams[] = { "z", "t", "u", "v", "r" };
    const QStringList levels = QStringList ()
            << "200" << "300" << "400" << "500" << "600" << "700" << "850" << "925";
    const QStringList letters = QStringList ()
            << "2" << "3" << "4" << "5" << "6" << "7" << "8" << "9";
    const bool allLevels = a.contains ("skewt");
    for (int i = 0; i < levels.size (); i++) {
        if (! allLevels && ! a.contains (letters.at (i)))
            continue;
        for (const char* prm : levelParams)
            add (QString::fromLatin1 (prm), "pl", levels.at (i));
    }
    return out;
}

//---------------------------------------------------------------------------
QStringList EcmwfProvider::buildUrls (const GribRequestParams& p) const
{
    // This provider never downloads whole step files; everything goes
    // through the index/range path below.
    Q_UNUSED (p);
    return QStringList ();
}

QStringList EcmwfProvider::buildIndexUrls (const GribRequestParams& p) const
{
    QStringList urls;
    if (! supportsModel (p.model))
        return urls;
    if (fieldsFor (p).isEmpty ())
        return urls;

    const QDateTime runDt = resolveRun (p.cycle);
    const QString base = "https://data.ecmwf.int/forecasts/"
            + runDt.toString ("yyyyMMdd") + "/"
            + runDt.toString ("HH") + "z/ifs/0p25/oper/";
    const QString stamp = runDt.toString ("yyyyMMddHH") + "0000";

    const int maxHour = p.days * 24;
    int step = (p.interval > 0) ? p.interval : 3;
    if (step <= 0)
        step = 3;

    for (int h = 0; h <= maxHour; h += step) {
        // 00/12Z runs go 3-hourly to +144 h then 6-hourly to +360 h;
        // 06/18Z stop at +144 h. Missing steps 404 and are skipped.
        urls << base + stamp + "-" + QString::number (h) + "h-oper-fc.index";
    }
    return urls;
}

//---------------------------------------------------------------------------
// Parse one .index body (JSON lines, one GRIB field per record) and emit a
// byte-range task for every requested field it contains. The .grib2 URL is
// the index URL with the extension swapped; offsets are stable for the
// lifetime of the published file.
//---------------------------------------------------------------------------
QList<GribRangeTask> EcmwfProvider::expandIndex (const QString& indexUrl,
        const QByteArray& indexBody,
        const GribRequestParams& p) const
{
    QList<GribRangeTask> tasks;
    if (! indexUrl.endsWith (".index"))
        return tasks;

    QString gribUrl = indexUrl;
    gribUrl.chop (QStringLiteral (".index").size ());
    gribUrl += ".grib2";

    const QList<Field> want = fieldsFor (p);
    if (want.isEmpty ())
        return tasks;

    const QList<QByteArray> lines = indexBody.split ('\n');
    for (const QByteArray& line : lines) {
        if (line.trimmed ().isEmpty ())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson (line);
        if (! doc.isObject ())
            continue;
        const QJsonObject o = doc.object ();
        const QString param   = o["param"].toString ();
        const QString levtype = o["levtype"].toString ();
        // surface records carry no levelist; QString() keeps them equal
        const QString levelist = o["levelist"].toString ();
        for (const Field& f : want) {
            if (f.param == param && f.levtype == levtype
                && f.levelist == levelist) {
                GribRangeTask t;
                t.url   = gribUrl;
                t.begin = static_cast<qint64> (o["_offset"].toDouble ());
                t.end   = t.begin + static_cast<qint64> (o["_length"].toDouble ()) - 1;
                tasks << t;
                break;   // one record per field; stop at the first match
            }
        }
    }
    return tasks;
}

//---------------------------------------------------------------------------
QString EcmwfProvider::suggestedFileName (const GribRequestParams& p) const
{
    const QDateTime runDt = resolveRun (p.cycle);
    return QString ("ECMWF_%1_%2d.grb")
            .arg (runDt.toString ("yyyyMMdd_hh"))
            .arg (p.days);
}

//---------------------------------------------------------------------------
QString EcmwfProvider::waveModelFor (const GribRequestParams& p) const
{
    // The wave streams exist in the open-data archive but are not wired to
    // any dialog wave model; waves come from NOMADS/DWD instead.
    Q_UNUSED (p);
    return QString ();
}