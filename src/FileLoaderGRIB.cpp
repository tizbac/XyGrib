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

#include <climits>

#include "FileLoaderGRIB.h"
#include "NoaaNomadsProvider.h"
#include "IconProvider.h"
#include "Util.h"

//===============================================================================
// Direct download only.
//
// The legacy two-step broker protocol (getmygribs2.php on grbsrv.opengribs.org)
// has been removed entirely: that server is gone and will not come back. Every
// request goes straight to the upstream providers, which crop server-side; the
// per-step responses are concatenated into a single multi-message GRIB2 buffer
// that the reader already knows how to load.
//===============================================================================

//-------------------------------------------------------------------------------
FileLoaderGRIB::FileLoaderGRIB (QNetworkAccessManager *manager, QWidget *parent)
			: FileLoader (manager)
{
	this->parent = parent;
	downloadError = false;
    localIndex = 0;
    localTotal = 0;
    localDone = 0;
    localFetched = 0;
    localSkipped = 0;
    localCoordCount = 0;
    localCurDone = 0;
    localCurTotal = 0;
}
//-------------------------------------------------------------------------------
FileLoaderGRIB::~FileLoaderGRIB ()
{
    for (int i = 0; i < localReplies.size(); i++) {
        localReplies[i]->deleteLater ();
    }
    localReplies.clear ();
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::stop ()
{
    for (int i = 0; i < localReplies.size(); i++) {
        localReplies[i]->close ();
    }
    if (! localReplies.isEmpty())
        downloadError = true;
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::abort ()
{
    for (int i = 0; i < localReplies.size(); i++) {
        localReplies[i]->abort ();
    }
    if (! localReplies.isEmpty())
        downloadError = true;
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::getGribFile(
        const QString& atmModel,
        float x0, float x1, float y0, float y1,
        float resolution, int interval, int days,
        const QString& cycle,
        bool wind, bool pressure, bool rain,
        bool cloud, bool temp, bool humid, bool isotherm0,
        bool snowDepth,
		bool snowCateg, bool frzRainCateg,
        bool CAPEsfc, bool CINsfc, bool reflectivity,
		bool altitudeData200,
		bool altitudeData300,
		bool altitudeData400,
		bool altitudeData500,
		bool altitudeData600,
		bool altitudeData700,
		bool altitudeData850,
		bool altitudeData925,
		bool skewTData,
		bool GUSTsfc,
        const QString& wvModel,
        bool sgwh,
        bool swell,
        bool wwav
	)
{
    // Nothing selected -> nothing to do. The dialog disables its Download
    // button in that case; this is the safety net.
    const bool anyAtm = wind || pressure || rain || cloud || temp || humid ||
            isotherm0 || snowDepth || snowCateg || frzRainCateg ||
            CAPEsfc || CINsfc || reflectivity || GUSTsfc || skewTData ||
            altitudeData200 || altitudeData300 || altitudeData400 ||
            altitudeData500 || altitudeData600 || altitudeData700 ||
            altitudeData850 || altitudeData925;
    const bool anyWave = sgwh || swell || wwav;
    if (! anyAtm && ! anyWave)
    {
        emit signalGribLoadError (tr("No atmospheric or wave parameters were selected"));
        downloadError = true;
        return;
    }

    GribRequestParams p = buildLocalParams (atmModel, x0, y0, x1, y1, resolution,
                      interval, days, cycle,
                      wind, pressure, rain, cloud, temp, humid, isotherm0,
                      snowDepth, snowCateg, frzRainCateg, CAPEsfc, CINsfc,
                      reflectivity,
                      altitudeData200, altitudeData300, altitudeData400,
                      altitudeData500, altitudeData600, altitudeData700,
                      altitudeData850, altitudeData925,
                      skewTData, GUSTsfc,
                      wvModel, sgwh, swell, wwav);
    startLocalDownload (p);
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::slotNetworkError (QNetworkReply::NetworkError /*err*/)
{
    if (downloadError)
        return;
    QNetworkReply *reply = qobject_cast<QNetworkReply *> (sender ());
    if (! reply)
        return;
    // Transport-level failure (DNS, TLS, timeout, ...): fatal for the whole
    // download. HTTP-level failures (404 & friends) arrive through finished()
    // with a body and are handled per file in slotLocalStepFinished().
    emit signalGribLoadError (tr("Network error: %1").arg (reply->errorString ()));
    downloadError = true;
}

//===============================================================================
// Direct-provider download
//===============================================================================

//-------------------------------------------------------------------------------
// Translate the dialog's widget flags into a plain request object. Kept
// separate from getGribFile so the mapping is in one place and the URL builder
// does not need to know about booleans.
//-------------------------------------------------------------------------------
GribRequestParams FileLoaderGRIB::buildLocalParams (const QString& atmModel,
                                       float x0, float y0, float x1, float y1,
                                       float resolution, int interval, int days,
                                       const QString& cycle,
                                       bool wind, bool pressure, bool rain,
                                       bool cloud, bool temp, bool humid,
                                       bool isotherm0, bool snowDepth,
                                       bool snowCateg, bool frzRainCateg,
                                       bool CAPEsfc, bool CINsfc,
                                       bool reflectivity,
                                       bool altitudeData200, bool altitudeData300,
                                       bool altitudeData400, bool altitudeData500,
                                       bool altitudeData600, bool altitudeData700,
                                       bool altitudeData850, bool altitudeData925,
                                       bool skewTData, bool GUSTsfc,
                                       const QString& wvModel,
                                       bool sgwh, bool swell, bool wwav)
{
    GribRequestParams p;
    p.model      = atmModel;
    p.waveModel  = wvModel;
    p.cycle      = cycle;
    p.x0 = x0; p.y0 = y0;
    p.x1 = x1; p.y1 = y1;
    p.resolution = resolution;
    p.interval   = interval;
    p.days       = days;

    QStringList& a = p.atmParams;
    if (wind)        a << "W";
    if (pressure)    a << "P";
    if (rain)        a << "R";
    if (cloud)       a << "C";
    if (temp)        a << "T";
    if (humid)       a << "H";
    if (isotherm0)   a << "I";
    if (snowDepth)   a << "S";
    if (snowCateg)   a << "s";
    if (frzRainCateg) a << "Z";
    if (CAPEsfc)     a << "c";
    if (CINsfc)      a << "i";
    if (reflectivity) a << "r";
    if (GUSTsfc)     a << "G";
    if (altitudeData200) a << "2";
    if (altitudeData300) a << "3";
    if (altitudeData400) a << "4";
    if (altitudeData500) a << "5";
    if (altitudeData600) a << "6";
    if (altitudeData700) a << "7";
    if (altitudeData850) a << "8";
    if (altitudeData925) a << "9";
    if (skewTData)   a << "skewt";

    QStringList& w = p.waveParams;
    if (sgwh)  w << "s";
    if (swell) w << "H" << "D" << "P";
    if (wwav)  w << "h" << "d" << "p";

    return p;
}

//-------------------------------------------------------------------------------
// A GRIB message always starts with the 4-byte magic "GRIB". Upstream returns
// an HTML error page (with a non-200 status) for a cycle that is not published
// yet, so checking the magic is how we tell a real file from an error body
// without trusting the status code alone.
//-------------------------------------------------------------------------------
bool FileLoaderGRIB::looksLikeGrib (const QByteArray& data)
{
    return data.size() >= 4 && data.startsWith ("GRIB");
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::startLocalDownload (const GribRequestParams& p)
{
    arrayContent.clear ();
    localReplies.clear ();
    localDone    = 0;
    localIndex   = 0;
    downloadError = false;
    localFetched = 0;
    localSkipped = 0;
    localCoordCount = 0;
    localCurDone = 0;
    localCurTotal = 0;

    QStringList urls;
    QString sourceName;
    QString suggested;

    if (IconProvider::supportsModel (p.model)) {
        IconProvider icon;
        urls        = icon.buildUrls (p);
        sourceName  = icon.name ();
        suggested   = icon.suggestedFileName (p);

        // ICON covers the atmosphere; an optional wave overlay still comes
        // from NOMADS because the DWD wave trees the broker used are gone.
        if (p.waveModel != "None" && p.waveModel != "") {
            GribRequestParams waveParams = p;
            waveParams.model = "None";
            waveParams.atmParams.clear ();
            NoaaNomadsProvider waves;
            const QStringList waveUrls = waves.buildUrls (waveParams);
            if (! waveUrls.isEmpty ()) {
                urls += waveUrls;
                sourceName += " + " + waves.name ();
            }
        }
    }
    else {
        NoaaNomadsProvider noaa;
        urls        = noaa.buildUrls (p);
        sourceName  = noaa.name ();
        suggested   = noaa.suggestedFileName (p);
    }

    localUrls      = urls;
    localTotal     = localUrls.size ();
    localSuggested = suggested;
    if (IconProvider::supportsModel (p.model) && localTotal >= 2
        && localUrls.at (0).contains ("/CLAT/")
        && localUrls.at (1).contains ("/CLON/")) {
        localCoordCount = 2;
    }

    if (localUrls.isEmpty()) {
        emit signalGribLoadError (
                tr("No direct download source is available for model %1 with "
                   "waves %2. The old broker backend has been removed; this "
                   "combination is not served by any provider yet.")
                    .arg (p.model, p.waveModel));
        downloadError = true;
        return;
    }

    emit signalGribSendMessage (
            tr("Downloading %1 files directly from %2...")
                .arg (localTotal).arg (sourceName));
    emitDownloadProgress ();
    emit signalGribStartLoadData ();

    fetchNextLocalUrl ();
}

//-------------------------------------------------------------------------------
// Fetches one URL at a time. Sequential rather than parallel so a long horizon
// does not open dozens of sockets against NOMADS at once and so partial
// failures leave a coherent prefix of the timeline.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::fetchNextLocalUrl ()
{
    if (downloadError)
        return;

    if (localIndex >= localUrls.size ()) {
        // All steps landed. A GRIB2 file is a concatenation of self-contained
        // messages, so the accumulated buffer is already a valid file.
        localCurDone = 0;
        localCurTotal = 0;
        emitDownloadProgress ();   // park both bars in their end state
        if (! looksLikeGrib (arrayContent)) {
            emit signalGribLoadError (
                    tr("Upstream did not return GRIB data. The forecast cycle may "
                       "not be published yet, or the area is not covered by this model."));
            downloadError = true;
            return;
        }
        if (localFetched <= localCoordCount) {
            emit signalGribLoadError (
                    tr("No forecast fields were available for this request. "
                       "The forecast cycle may still be publishing."));
            downloadError = true;
            return;
        }
        if (arrayContent.size () < 80) {
            emit signalGribLoadError (tr("Empty file."));
            downloadError = true;
            return;
        }
        if (localSkipped > 0) {
            emit signalGribSendMessage (
                    tr("Skipped %1 unavailable field(s).").arg (localSkipped));
        }
        emit signalGribSendMessage (tr("Finish")
                + QString (" %1 kb").arg (arrayContent.size () / 1024.0, 0, 'f', 1));
        emit signalGribDataReceived (&arrayContent, localSuggested);
        return;
    }

    const QString url = localUrls.at (localIndex);
    emit signalGribSendMessage (
            tr("Step %1 of %2...").arg (localIndex + 1).arg (localTotal));

    QNetworkRequest request = Util::makeNetworkRequest (url);
    // NOMADS currently returns raw GRIB rather than a content-encoded body,
    // but asking for identity keeps it that way and guarantees Content-Length
    // stays meaningful for the progress display.
    request.setRawHeader ("Accept-Encoding", "identity");
    QNetworkReply *reply = networkManager->get (request);
    localReplies.append (reply);

    connect (reply, SIGNAL (downloadProgress (qint64,qint64)),
             this, SLOT (slotLocalStepProgress (qint64,qint64)));
    connect (reply, SIGNAL (errorOccurred(QNetworkReply::NetworkError)),
             this, SLOT (slotNetworkError (QNetworkReply::NetworkError)));
    connect (reply, SIGNAL (finished()),
             this, SLOT (slotLocalStepFinished ()));
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::slotLocalStepProgress (qint64 done, qint64 total)
{
    if (downloadError)
        return;
    localCurDone  = done;
    localCurTotal = total;
    emitDownloadProgress ();
}

//-------------------------------------------------------------------------------
// Pushes the two-bar progress state to the dialog. The overall bar counts
// files (a stable denominator that can never run backwards); the per-file bar
// is the byte progress of the file in flight. allBytesDone feeds the speed
// display in the dialog.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::emitDownloadProgress ()
{
    emit signalGribDownloadProgress (localIndex, localTotal,
            localCurDone, localCurTotal,
            localDone + localCurDone);
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::slotLocalStepFinished ()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *> (sender ());
    if (! reply)
        return;

    if (downloadError) {
        reply->deleteLater ();
        return;
    }

    const QByteArray body = reply->readAll ();
    const int httpStatus =
            reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).toInt ();

    reply->deleteLater ();
    localReplies.removeAll (reply);

    if (! looksLikeGrib (body)) {
        // Optional fields can legitimately be absent from a step that is
        // still being published (or a parameter may not exist for every
        // step).  Skip those rather than aborting the whole download, but
        // never skip the CLAT/CLON geometry the reader depends on.
        if (httpStatus == 404 && localIndex >= localCoordCount) {
            localSkipped++;
            localIndex++;
            localCurDone = 0;
            localCurTotal = 0;
            emitDownloadProgress ();
            emit signalGribSendMessage (
                    tr("Skipped unavailable field %1 of %2...")
                        .arg (localIndex).arg (localTotal));
            fetchNextLocalUrl ();
            return;
        }
        // Not a GRIB message: an error page, a redirect body, or an empty
        // response. Report it rather than silently writing a corrupt file.
        emit signalGribLoadError (
                tr("Upstream returned no GRIB data for step %1 (HTTP %2). "
                   "The forecast cycle may not be published yet.")
                    .arg (localIndex + 1).arg (httpStatus));
        downloadError = true;
        return;
    }

    arrayContent.append (body);
    localDone += body.size ();
    localFetched++;
    localIndex++;
    localCurDone = 0;
    localCurTotal = 0;
    emitDownloadProgress ();
    fetchNextLocalUrl ();
}