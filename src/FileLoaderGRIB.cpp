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

#include <bzlib.h>

#include "FileLoaderGRIB.h"
#include "NoaaNomadsProvider.h"
#include "IconProvider.h"
#include "ItaliaMeteoProvider.h"
#include "DwdWaveProvider.h"
#include "EcmwfProvider.h"
#include "MeteoFranceProvider.h"
#include "Util.h"

#include <QTimer>
#include <QMessageBox>

//== retry policy for transient failures =======================================
// A step that fails at the transport level (connection closed/reset, timeout,
// DNS, TLS, ...) or with a server-side 5xx/429 is retried with exponential
// backoff - 10 retries, 1 s doubling, capped at 30 s. Only when those are
// exhausted is the user asked whether to retry the request manually or abort.
// HTTP 404 keeps its skip semantics (an unpublished field/step); other 4xx
// stay fatal as before.
static const int kFetchAttempts = 10;
static const int kBackoffBaseMs = 1000;
static const int kBackoffCapMs  = 30000;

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
// Provider dispatch. Atmospheric and wave components are resolved
// independently, so e.g. GFS + EWAM (NOMADS + DWD waves) or ICON + WW3
// (DWD + NOMADS) both work. A part with no provider aborts the whole request
// with a clear message rather than half-downloading silently.
//-------------------------------------------------------------------------------
static GribProvider* atmosphericProviderFor (const QString& model)
{
    // Providers are stateless; function-local singletons keep pointers stable.
    static IconProvider icon;
    static ItaliaMeteoProvider italiameteo;
    static NoaaNomadsProvider noaa;
    static EcmwfProvider ecmwf;
    static MeteoFranceProvider meteofrance;
    if (IconProvider::supportsModel (model))
        return &icon;
    if (ItaliaMeteoProvider::supportsModel (model))
        return &italiameteo;
    if (EcmwfProvider::supportsModel (model))
        return &ecmwf;
    if (MeteoFranceProvider::supportsModel (model))
        return &meteofrance;
    if (NoaaNomadsProvider::supportedModels ().contains (model))
        return &noaa;
    return nullptr;
}

//-------------------------------------------------------------------------------
static GribProvider* waveProviderFor (const QString& waveModel)
{
    static DwdWaveProvider dwd;
    static NoaaNomadsProvider noaa;
    if (DwdWaveProvider::supportsWaveModel (waveModel))
        return &dwd;
    if (NoaaNomadsProvider::supportedWaveModels ().contains (waveModel))
        return &noaa;
    return nullptr;
}

//-------------------------------------------------------------------------------
bool FileLoaderGRIB::atmModelSupportsCrop (const QString& model)
{
    GribProvider* p = atmosphericProviderFor (model);
    return p != nullptr && p->supportsCrop ();
}

bool FileLoaderGRIB::waveModelSupportsCrop (const QString& waveModel)
{
    GribProvider* p = waveProviderFor (waveModel);
    return p != nullptr && p->supportsCrop ();
}

//-------------------------------------------------------------------------------
// DWD wave products arrive bzip2-compressed (.grib2.bz2). Detected by magic
// bytes rather than URL suffix so any re-encoding still works. libbz2's
// streaming decompressor over the in-memory buffer (the project already links
// libbz2; zuFile.cpp uses the same library for .bz2 GRIB files).
//-------------------------------------------------------------------------------
static QByteArray decompressBz2 (const QByteArray& body)
{
    // Zero-initialised: BZ2_bzDecompressInit fills most fields, but a
    // garbage stack struct has bitten us once already in the field.
    bz_stream stream = {};
    if (BZ2_bzDecompressInit (&stream, 0, 0) != BZ_OK)
        return QByteArray ();

    QByteArray out;
    out.reserve (qMax (body.size () * 8, 65536));

    stream.next_in  = const_cast<char *> (body.constData ());
    stream.avail_in = static_cast<unsigned int> (body.size ());

    bool ok = true;
    while (ok) {
        char chunk[65536];
        stream.next_out  = chunk;
        stream.avail_out = sizeof (chunk);
        const int ret = BZ2_bzDecompress (&stream);
        out.append (chunk, sizeof (chunk) - stream.avail_out);
        if (ret == BZ_STREAM_END)
            break;
        if (ret != BZ_OK)
            ok = false;    // BZ_BUF_ERROR: truncated input or not bzip2
        else if (stream.avail_in == 0)
            ok = false;    // wants more input but none is left: truncated
    }

    BZ2_bzDecompressEnd (&stream);
    return ok ? out : QByteArray ();
}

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
    localAttempt = 0;
    localCurDone = 0;
    localCurTotal = 0;
    localResolving = false;
    localCurrentIsIndex = false;
}
//-------------------------------------------------------------------------------
FileLoaderGRIB::~FileLoaderGRIB ()
{
    // Flag first so the error/finished handlers (which the aborts below run
    // synchronously) do not schedule retries during teardown; abort now
    // rather than waiting for deleteLater to destroy the replies.
    downloadError = true;
    const QList<QNetworkReply *> replies = localReplies;
    localReplies.clear ();   // re-entrant handlers must not see this list
    for (int i = 0; i < replies.size(); i++) {
        if (replies[i] == nullptr)
            continue;
        replies[i]->abort ();
        replies[i]->deleteLater ();
    }
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::stop ()
{
    // Flag first: closing a reply runs the error/finished handlers
    // synchronously and they must not schedule retries for a download that
    // is being stopped. Iterate over a copy: those handlers also remove
    // replies from localReplies, and walking the live list would skip
    // replies (missed aborts).
    downloadError = true;
    const QList<QNetworkReply *> replies = localReplies;
    for (int i = 0; i < replies.size(); i++) {
        replies[i]->close ();
    }
}

//-------------------------------------------------------------------------------
void FileLoaderGRIB::abort ()
{
    downloadError = true;
    const QList<QNetworkReply *> replies = localReplies;
    for (int i = 0; i < replies.size(); i++) {
        replies[i]->abort ();
    }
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
}//-------------------------------------------------------------------------------
void FileLoaderGRIB::slotNetworkError (QNetworkReply::NetworkError /*err*/)
{
    if (downloadError)
        return;
    QNetworkReply *reply = qobject_cast<QNetworkReply *> (sender ());
    if (! reply)
        return;
    // Qt also emits errorOccurred for HTTP status errors (404 & friends).
    // Those are per-file decisions taken in slotLocalStepFinished() (skip
    // unpublished fields, fail on real errors) - never retry or abort them
    // here, or a 404 would burn the whole retry budget and skip the
    // per-file logic.
    if (reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).isValid ())
        return;
    // Transport-level failure (connection closed/reset, timeout, DNS, TLS,
    // ...): usually transient - retry the same step with exponential
    // backoff instead of aborting the whole download.
    if (localAttempt < kFetchAttempts) {
        scheduleRetry (reply->errorString ());
        return;
    }
    askUserRetry (reply->errorString ());
}

//-------------------------------------------------------------------------------
// Re-issues the step currently in flight (same URL, same byte range). Used by
// the backoff timer and by the manual-retry prompt; the attempt counter is
// reset only when a new step begins (fetchNextLocalUrl), so a retry never
// restarts the backoff ramp.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::retryCurrentStep ()
{
    if (downloadError)
        return;
    if (localCurrentIsIndex) {
        startFetch (localCurrentIndex.url, -1, -1);
    }
    else if (localIndex < localTasks.size ()) {
        const GribRangeTask& task = localTasks.at (localIndex);
        startFetch (task.url, task.begin, task.end);
    }
}

//-------------------------------------------------------------------------------
// Schedules the next automatic retry of the current step: exponential
// backoff (1 s doubling, capped at 30 s), reported to the dialog.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::scheduleRetry (const QString& why)
{
    if (downloadError)
        return;
    localAttempt++;
    const int waitMs =
            qMin (kBackoffBaseMs * (1 << (localAttempt - 1)), kBackoffCapMs);
    // %4 (the free-form reason, which may contain percent-escapes like
    // "%2F") must be substituted LAST: an earlier .arg() would otherwise
    // match the "%2" inside "%2F" and rewrite the reason text.
    emit signalGribSendMessage (
            tr("Request failed - retry %1 of %2 in %3 s (%4)")
                    .arg (localAttempt)
                    .arg (kFetchAttempts)
                    .arg (waitMs / 1000)
                    .arg (why));
    QTimer::singleShot (waitMs, this, [this] { retryCurrentStep (); });
}

//-------------------------------------------------------------------------------
// All automatic attempts are used up: ask the user whether to retry the
// request manually or abort the whole download. The loader is a QObject, but
// it owns a pointer to the download dialog, so the question can be modal on
// top of it.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::askUserRetry (const QString& why)
{
    if (downloadError)
        return;
    const QMessageBox::StandardButton btn = QMessageBox::question (
            parent,
            tr("Download failed"),
            tr("The last request failed after %1 attempts (%2).\n\n"
               "Retry this request, or abort the download?")
                    .arg (kFetchAttempts)
                    .arg (why),
            QMessageBox::Retry | QMessageBox::Cancel,
            QMessageBox::Retry);
    if (btn == QMessageBox::Retry) {
        localAttempt = 0;
        retryCurrentStep ();
    } else {
        // Set the flag BEFORE emitting: the dialog reacts to the error signal
        // with a modal, and while that modal's nested loop runs the loader
        // must not schedule retries or stack more modals on top of it.
        downloadError = true;
        emit signalGribLoadError (
                tr("Download aborted by user after %1 failed attempts.")
                        .arg (kFetchAttempts));
    }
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
    localAttempt = 0;
    localCurDone = 0;
    localCurTotal = 0;

    const bool hasAtm  = (p.model != "None" && ! p.model.isEmpty ())
                         && ! p.atmParams.isEmpty ();
    const bool hasWave = (p.waveModel != "None" && ! p.waveModel.isEmpty ())
                         && ! p.waveParams.isEmpty ();

    QList<GribRangeTask> tasks;       // plain whole-file tasks
    int coordCount = 0;
    localSourceName.clear ();
    localSuggested.clear ();
    localIndexQueue.clear ();
    localResolving      = false;
    localCurrentIsIndex = false;

    if (hasAtm) {
        GribProvider* prov = atmosphericProviderFor (p.model);
        if (! prov) {
            emit signalGribLoadError (
                    tr("No download source is available for model %1.")
                        .arg (p.model));
            downloadError = true;
            return;
        }
        GribRequestParams atm = p;
        atm.waveModel = "None";
        const QStringList idx = prov->buildIndexUrls (atm);
        if (! idx.isEmpty ()) {
            // Index-based provider (ECMWF open data): the small descriptor
            // files are resolved first and expanded into byte-range tasks.
            for (const QString& u : idx) {
                IndexRequest req;
                req.url      = u;
                req.provider = prov;
                req.params   = atm;
                localIndexQueue.append (req);
            }
        }
        else {
            const QStringList u = prov->buildUrls (atm);
            if (! u.isEmpty ())
                fprintf (stderr, "URL0 %s\n", qPrintable (u.first ()));
            if (u.isEmpty ()) {
                const QString why = prov->unavailableReason (atm);
                emit signalGribLoadError (
                        tr("%1 returned no files for model %2 with the selected "
                           "parameters.%3")
                            .arg (prov->name (), p.model,
                                  why.isEmpty () ? QString ()
                                                 : QString (" %1").arg (why)));
                downloadError = true;
                return;
            }
            for (const QString& s : u) {
                GribRangeTask t;
                t.url = s;
                tasks << t;
            }
            // ICON's leading CLAT/CLON pair describes the native grid for the
            // reader and must never be skipped on 404.
            if (IconProvider::supportsModel (p.model) && u.size () >= 2
                && u.at (0).contains ("/CLAT/")
                && u.at (1).contains ("/CLON/"))
                coordCount = 2;
        }
        if (! localSourceName.isEmpty ())
            localSourceName += " + ";
        localSourceName += prov->name ();
        if (localSuggested.isEmpty ())
            localSuggested = prov->suggestedFileName (atm);
    }

    if (hasWave) {
        GribProvider* prov = waveProviderFor (p.waveModel);
        if (! prov) {
            emit signalGribLoadError (
                    tr("No download source is available for wave model %1.")
                        .arg (p.waveModel));
            downloadError = true;
            return;
        }
        GribRequestParams wv = p;
        wv.model = "None";
        wv.atmParams.clear ();
        const QStringList u = prov->buildUrls (wv);
        if (u.isEmpty ()) {
            emit signalGribLoadError (
                    tr("%1 returned no files for wave model %2 with the "
                       "selected parameters.")
                        .arg (prov->name (), p.waveModel));
            downloadError = true;
            return;
        }
        for (const QString& s : u) {
            GribRangeTask t;
            t.url = s;
            tasks << t;
        }
        if (! localSourceName.isEmpty ())
            localSourceName += " + ";
        localSourceName += prov->name ();
        if (localSuggested.isEmpty ())
            localSuggested = prov->suggestedFileName (wv);
    }

    localTasks      = tasks;
    localTotal      = localTasks.size ();
    localCoordCount = coordCount;
    localResolving  = ! localIndexQueue.isEmpty ();

    if (localTasks.isEmpty () && ! localResolving) {
        emit signalGribLoadError (
                tr("No direct download source is available for model %1 with "
                   "waves %2. The old broker backend has been removed; this "
                   "combination is not served by any provider yet.")
                    .arg (p.model, p.waveModel));
        downloadError = true;
        return;
    }

    if (localResolving) {
        emit signalGribSendMessage (
                tr("Resolving field offsets from %1...")
                    .arg (localSourceName));
    }
    else {
        emit signalGribSendMessage (
                tr("Downloading %1 files directly from %2...")
                    .arg (localTotal).arg (localSourceName));
    }
    emitDownloadProgress ();
    emit signalGribStartLoadData ();

    fetchNextLocalUrl ();
}

//-------------------------------------------------------------------------------
// Fetches one URL at a time. Sequential rather than parallel so a long horizon
// does not open dozens of sockets at once and so partial failures leave a
// coherent prefix of the timeline. Index-based providers resolve their
// descriptor files first; those expand into the byte-range tasks walked here.
//-------------------------------------------------------------------------------
void FileLoaderGRIB::fetchNextLocalUrl ()
{
    if (downloadError)
        return;

    // A new logical step starts here: its retry budget is fresh.
    localAttempt = 0;

    if (localResolving) {
        if (! localIndexQueue.isEmpty ()) {
            const IndexRequest req = localIndexQueue.takeFirst ();
            localCurrentIsIndex = true;
            localCurrentIndex   = req;
            emit signalGribSendMessage (
                    tr("Resolving field offsets (%1 to go)...")
                        .arg (localIndexQueue.size ()));
            startFetch (req.url, -1, -1);
            return;
        }
        // All descriptors arrived and were expanded as they came.
        localResolving      = false;
        localCurrentIsIndex = false;
        localTotal          = localTasks.size ();
        if (localTasks.isEmpty ()) {
            emit signalGribLoadError (
                    tr("The upstream index described none of the requested "
                       "fields. The forecast cycle may not be published yet."));
            downloadError = true;
            return;
        }
        emit signalGribSendMessage (
                tr("Downloading %1 files directly from %2...")
                    .arg (localTotal).arg (localSourceName));
        emitDownloadProgress ();
    }

    if (localIndex >= localTasks.size ()) {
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

    const GribRangeTask& task = localTasks.at (localIndex);
    emit signalGribSendMessage (
            tr("Step %1 of %2...").arg (localIndex + 1).arg (localTotal));
    localCurrentIsIndex = false;
    startFetch (task.url, task.begin, task.end);
}

//-------------------------------------------------------------------------------
// Issues one GET, optionally for a closed byte range (inclusive). Range
// requests are how the ECMWF index path pulls single fields out of the big
// per-step files; begin < 0 means "whole resource".
//-------------------------------------------------------------------------------
void FileLoaderGRIB::startFetch (const QString& url, qint64 begin, qint64 end)
{
    QNetworkRequest request = Util::makeNetworkRequest (url);
    // Upstreams return raw GRIB rather than content-encoded bodies; asking
    // for identity keeps it that way and Content-Length stays meaningful for
    // the progress display.
    request.setRawHeader ("Accept-Encoding", "identity");
    if (begin >= 0 && end >= begin)
        request.setRawHeader ("Range",
                QByteArray ("bytes=") + QByteArray::number (begin)
                + "-" + QByteArray::number (end));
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
        // Stopped/aborted download: drop the reply from the tracking list
        // BEFORE deleteLater. Leaving a dangling pointer there made
        // ~FileLoaderGRIB call abort() on freed memory (crash on Stop).
        localReplies.removeAll (reply);
        reply->deleteLater ();
        return;
    }

    if (reply->error () != QNetworkReply::NoError
        && ! reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).isValid ()) {
        // Transport-failed reply (no HTTP status): slotNetworkError() already
        // decided between a backoff retry and the manual-retry prompt; discard
        // the reply. HTTP-status errors keep their body and flow on to the
        // per-file skip/fail logic below.
        reply->deleteLater ();
        localReplies.removeAll (reply);
        return;
    }

    QByteArray body = reply->readAll ();
    const int httpStatus =
            reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).toInt ();

    // Server-side transient failure (or rate limit): same retry path as
    // transport errors. 404 keeps its skip semantics below; other 4xx stay
    // fatal as before.
    if (httpStatus >= 500 || httpStatus == 429) {
        reply->deleteLater ();
        localReplies.removeAll (reply);
        if (localAttempt < kFetchAttempts) {
            scheduleRetry (QString ("HTTP %1").arg (httpStatus));
        } else {
            askUserRetry (QString ("HTTP %1").arg (httpStatus));
        }
        return;
    }

    // Descriptor fetch (index-based providers): the body is a text index,
    // never GRIB. Expand it into byte-range tasks and keep going.
    if (localCurrentIsIndex) {
        localCurrentIsIndex = false;
        reply->deleteLater ();
        localReplies.removeAll (reply);
        if (httpStatus == 404) {
            // That forecast step is not published yet; skip it like an
            // unpublished field.
            localSkipped++;
            emit signalGribSendMessage (
                    tr("Skipped unpublished step (%1 to go)...")
                        .arg (localIndexQueue.size ()));
            fetchNextLocalUrl ();
            return;
        }
        const QList<GribRangeTask> expanded = localCurrentIndex.provider
                ->expandIndex (localCurrentIndex.url, body,
                               localCurrentIndex.params);
        if (expanded.isEmpty ()) {
            localSkipped++;
            emit signalGribSendMessage (
                    tr("Skipped step with none of the requested fields..."));
        }
        else {
            for (const GribRangeTask& t : expanded)
                localTasks.append (t);
        }
        fetchNextLocalUrl ();
        return;
    }

    // DWD wave products arrive bzip2-compressed; decompress before the
    // GRIB-magic validation and the concatenation.
    if (body.startsWith ("BZh")) {
        const QByteArray plain = decompressBz2 (body);
        if (plain.isEmpty ()) {
            emit signalGribLoadError (
                    tr("Could not decompress the bzip2 payload of step %1.")
                        .arg (localIndex + 1));
            downloadError = true;
            return;
        }
        body = plain;
    }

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