/**********************************************************************
XyGrib: meteorologic GRIB file data viewer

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

#include "DialogDownloadMaps.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <bzlib.h>
#include "Util.h"

//-------------------------------------------------------------------------------
// Where the pack is hosted: our own release, so the download does not
// depend on a third-party file server staying online.
static const char *kMapDataUrl =
        "https://github.com/tizbac/XyGrib/releases/download/"
        "v1.3.0-data-gshhs/";

// {target file, compressed size (MB), tier} - tier 0 files are the high
// detail set, tier 1 adds the full detail set.
struct MapDataFile {
    const char *name;
    double mb;
    int tier;
};

static const MapDataFile kFiles[] = {
    { "gshhs_1.rim",       16.0, 0 },
    { "rangs_1.cat",        0.2, 0 },
    { "rangs_1.cel",        1.8, 0 },
    { "wdb_borders_h.b",    0.9, 0 },
    { "wdb_rivers_h.b",     4.4, 0 },
    { "gshhs_0.rim",       69.6, 1 },
    { "rangs_0.cat",        0.2, 1 },
    { "rangs_0.cel",        2.1, 1 },
    { "wdb_borders_f.b",    4.8, 1 },
    { "wdb_rivers_f.b",    15.5, 1 },
};

//-------------------------------------------------------------------------------
QString DialogDownloadMaps::installDir ()
{
    // One source of truth with the readers' search path.
    return Util::pathGshhsExtra ();
}

//-------------------------------------------------------------------------------
static QByteArray bz2Decompress (const QByteArray& in)
{
    // Same pattern as FileLoaderGRIB's wave-decompression helper: the
    // stream struct must be zero-initialised, and next_in is char* by API.
    bz_stream stream = {};
    if (BZ2_bzDecompressInit (&stream, 0, 0) != BZ_OK)
        return QByteArray ();
    QByteArray out;
    out.reserve (qMax (in.size () * 8, 65536));
    stream.next_in  = const_cast<char *> (in.constData ());
    stream.avail_in = static_cast<unsigned int> (in.size ());
    bool ok = true;
    while (ok) {
        char chunk[65536];
        stream.next_out  = chunk;
        stream.avail_out = sizeof (chunk);
        const int ret = BZ2_bzDecompress (&stream);
        out.append (chunk, sizeof (chunk) - stream.avail_out);
        if (ret == BZ_STREAM_END)
            break;
        if (ret != BZ_OK || stream.avail_in == 0)
            ok = false;   // truncated or not bzip2
    }
    BZ2_bzDecompressEnd (&stream);
    return out;
}

//-------------------------------------------------------------------------------
DialogDownloadMaps::DialogDownloadMaps (QWidget *parent)
    : QDialog (parent)
{
    setWindowTitle (tr("High-resolution maps"));
    nam = new QNetworkAccessManager (this);
    // NOTE: no connect(nam->finished, onFileFinished): the manager emits
    // finished for EVERY reply, which re-entered the handler with the next
    // (empty) reply's buffer and made every file look unpackable.

    QVBoxLayout *lay = new QVBoxLayout (this);

    info = new QLabel (
            tr("The map data shipped with XyGrib is coarse. Download the "
               "optional high-resolution set for detailed coastlines and "
               "country borders?\n\n"
               "High detail: ~23 MB\n"
               "Full detail: ~115 MB\n\n"
               "The files are installed in\n%1\n")
                .arg (installDir ()));
    info->setWordWrap (true);
    lay->addWidget (info);

    bar = new QProgressBar (this);
    bar->setVisible (false);
    lay->addWidget (bar);

    QHBoxLayout *h = new QHBoxLayout;
    btHigh = new QPushButton (tr("Download high detail"), this);
    btFull = new QPushButton (tr("Download full detail"), this);
    btClose = new QPushButton (tr("Not now"), this);
    h->addWidget (btHigh);
    h->addWidget (btFull);
    h->addWidget (btClose);
    lay->addLayout (h);

    connect (btHigh, &QPushButton::clicked, this, [&] { startDownload (0); });
    connect (btFull, &QPushButton::clicked, this, [&] { startDownload (1); });
    connect (btClose, &QPushButton::clicked, this, &QDialog::reject);

    // Files already present: disable their buttons.
    const QDir dir (installDir ());
    bool haveHigh = true, haveFull = true;
    for (const MapDataFile& f : kFiles) {
        if (!dir.exists (QString::fromLatin1 (f.name))) {
            if (f.tier == 0) haveHigh = false;
            else haveFull = false;
        }
    }
    btHigh->setEnabled (!haveHigh);
    btFull->setEnabled (!haveFull);
    if (haveHigh)
        btHigh->setText (tr("High detail (installed)"));
    if (haveFull)
        btFull->setText (tr("Full detail (installed)"));

    resize (480, 260);
}

//-------------------------------------------------------------------------------
void DialogDownloadMaps::startDownload (int tier)
{
    files.clear ();
    sizes.clear ();
    quint64 total = 0;
    for (const MapDataFile& f : kFiles) {
        if (f.tier <= tier) {
            files.append (QString::fromLatin1 (f.name));
            sizes.append (QString::number (qRound64 (f.mb * 1048576)));
            total += qRound64 (f.mb * 1048576);
        }
    }
    if (files.isEmpty ())
        return;
    index = -1;
    doneBytes = 0;
    cancelled = false;
    btHigh->setEnabled (false);
    btFull->setEnabled (false);
    btClose->setText (tr("Cancel"));
    bar->setRange (0, int (total / (1024 * 1024)));
    bar->setValue (0);
    bar->setVisible (true);
    info->setText (tr("Downloading..."));
    startNextFile ();
}

//-------------------------------------------------------------------------------
void DialogDownloadMaps::startNextFile ()
{
    if (cancelled)
        return;
    index++;
    if (index >= files.size ()) {
        btClose->setText (tr("Close"));
        btClose->setEnabled (true);
        info->setText (tr("High-resolution maps are installed."));
        emit downloadFinished ();
        return;
    }
    attempts = 0;
    buffer.clear ();
    issueRequest ();
}

//-------------------------------------------------------------------------------
// Issue the GET for files.at(index). Split out so a failed transfer can be
// re-issued for the same file without advancing.
//-------------------------------------------------------------------------------
void DialogDownloadMaps::issueRequest ()
{
    const QString name = files.at (index);
    info->setText (tr("Downloading %1 (%2 of %3)...")
                           .arg (name).arg (index + 1).arg (files.size ()));
    reply = nam->get (QNetworkRequest (QUrl (QString::fromLatin1 (kMapDataUrl)
                                             + name + ".bz2")));
    connect (reply, &QNetworkReply::readyRead, this, [&] { buffer += reply->readAll (); });
    connect (reply, &QNetworkReply::errorOccurred, this,
             &DialogDownloadMaps::onFileError);
    connect (reply, &QNetworkReply::finished, this,
             &DialogDownloadMaps::onFileFinished);
}

//-------------------------------------------------------------------------------
// Re-issue the current file from scratch (simple and safe: a resumed
// transfer that the server answers with 200 instead of 206 would
// otherwise duplicate the prefix).
//-------------------------------------------------------------------------------
void DialogDownloadMaps::retryCurrentFile ()
{
    if (cancelled || index < 0 || index >= files.size ())
        return;
    buffer.clear ();
    issueRequest ();
}

//-------------------------------------------------------------------------------
void DialogDownloadMaps::onFileError ()
{
    if (cancelled || reply == nullptr)
        return;
    const QString err = reply->errorString ();
    reply->deleteLater ();
    reply = nullptr;
    // Transient transport failures (HTTP/2 stream resets, connection
    // closed mid-transfer) are common on long downloads: retry the same
    // file with exponential backoff before giving up.
    if (attempts < 5) {
        attempts++;
        const int waitMs = qMin (1000 * (1 << (attempts - 1)), 15000);
        info->setText (tr("Connection problem (%1) - retry %2 of 5 in %3 s...")
                               .arg (err).arg (attempts).arg (waitMs / 1000));
        QTimer::singleShot (waitMs, this, [&] { retryCurrentFile (); });
        return;
    }
    btHigh->setEnabled (true);
    btFull->setEnabled (true);
    btClose->setText (tr("Not now"));
    bar->setVisible (false);
    info->setText (tr("Download failed: %1").arg (err));
}

//-------------------------------------------------------------------------------
void DialogDownloadMaps::onFileFinished ()
{
    if (cancelled || reply == nullptr)
        return;
    if (reply->error () != QNetworkReply::NoError) {
        onFileError ();
        return;
    }
    const QString name = files.at (index);
    const QByteArray plain = bz2Decompress (buffer);
    if (plain.isEmpty ()) {
        onFileError ();
        info->setText (tr("Download failed: could not unpack %1").arg (name));
        return;
    }
    QDir dir;
    dir.mkpath (installDir ());
    QFile out (installDir () + name);
    if (!out.open (QIODevice::WriteOnly | QIODevice::Truncate)) {
        onFileError ();
        info->setText (tr("Download failed: cannot write %1").arg (name));
        return;
    }
    out.write (plain);
    out.close ();
    doneBytes += quint64 (sizes.at (index).toULongLong ());
    bar->setValue (int (doneBytes / (1024 * 1024)));
    reply->deleteLater ();
    reply = nullptr;
    startNextFile ();
}
