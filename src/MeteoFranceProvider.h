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

#ifndef METEOFRANCEPROVIDER_H
#define METEOFRANCEPROVIDER_H

#include "GribProvider.h"

#include <QDateTime>
#include <QList>
#include <QString>

//---------------------------------------------------------------------------
// Fetches Météo-France models (Arpege, Arpege-EU, Arome) through the
// "API Ciblée" WCS services at public-api.meteofrance.fr.
//
// Access requires a free account on portail-api.meteofrance.fr: the user
// subscribes to the model APIs and pastes the resulting API key into
// XyGrib's "API keys" dialog (setting mfApiKey). It is sent as the
// `apikey` query parameter, the pattern Météo-France's own examples use.
//
// The WCS GetCoverage service crops server-side (subset=lat/long) and
// returns one GRIB2 message per (parameter, level, step), which fits the
// provider model exactly. Because coverage ids embed the run timestamp
// and the exact parameter/level vocabulary is documented only partially,
// this provider works like the ECMWF one: buildIndexUrls returns the
// single GetCapabilities document, and expandIndex scans it for the
// coverage ids that exist, then emits one GetCoverage URL per requested
// step. Fields the catalogue does not know about are simply not requested
// - no blind 404s.
//
// Verified against the published documentation (2026-12): layer names,
// coverageid shape PARAM__LEVELTYPE___YYYY-MM-DDThh.mm.ssZ, subset
// syntax and the apikey parameter. NOT yet verified against a live
// authenticated response - the first real download with a valid key is
// the acceptance test.
//---------------------------------------------------------------------------
class MeteoFranceProvider : public GribProvider
{
    public:
        MeteoFranceProvider ();

        QString name () const override;
        QStringList buildUrls (const GribRequestParams& p) const override;
        QString suggestedFileName (const GribRequestParams& p) const override;
        QString waveModelFor (const GribRequestParams& p) const override;

        QStringList buildIndexUrls (const GribRequestParams& p) const override;
        QList<GribRangeTask> expandIndex (const QString& indexUrl,
                const QByteArray& indexBody,
                const GribRequestParams& p) const override;

        QString unavailableReason (const GribRequestParams& p) const override;

        static QStringList supportedModels ();
        static bool supportsModel (const QString& model);
        static QString apiKey ();

    private:
        // One requested field: what to look for in the catalogue and how
        // to subset the download.
        struct FieldSpec
        {
            QStringList nameHints;   // substrings a coverage id must contain
            QStringList excludeHints;// substrings that disqualify it
            QString     heightM;     // subset=height(...) when non-empty
            QString     pressurePa;  // subset=pressure(...) when non-empty
        };

        static QString wcsBaseUrl (const QString& model);
        static int     modelLagHours ();
        static QList<int> modelCycles (const QString& model);
        static QList<FieldSpec> fieldsFor (const GribRequestParams& p);
};

#endif // METEOFRANCEPROVIDER_H