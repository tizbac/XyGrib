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
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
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

// One downloadable map file. tier 0 files are the high detail set, tier 1
// adds the full detail set. Both the compressed transfer and the
// decompressed file have a known size and SHA-256 digest (from the release
// assets), so a truncated download or a half-unpacked file is never
// installed over a working map set.
struct MapDataFile {
    const char *name;
    quint64 compressedSize;
    qint64  plainSize;
    int     tier;
    const char *sha256;        // compressed .bz2 transfer
    const char *plainSha256;   // decompressed file on disk
};

static const MapDataFile kFiles[] = {
    { "gshhs_1.rim",     16785739, 20775224, 0,
      "c8a0ca76f4a4aefc9c2d34bdab2a924856677b08d32388b94907d14b20889245",
      "9d4c1f79287b46186465cdaba77b808e5f3402fbf1c958be4dd8da03eb47b3f9" },
    { "rangs_1.cat",       185530,   259200, 0,
      "2a2cc0686ec9d3e5c8beaa522f16ea5364868376c0013ac60d3b94ba0c1edc7f",
      "47011b4507033c0aaf7bf558873e6f58dd141ef879b3114461f73b68a7f8bc4d" },
    { "rangs_1.cel",      1927258,  5945492, 0,
      "4cb139fbadf5f4405ceb6be993e993df0a478461cd5059a6f73871cf68f777b1",
      "e4b27470cac69e61e268e24f4fc82a9d8aa7d68793cab185b96325a6c1c91ff6" },
    { "wdb_borders_h.b",   916791,  1030056, 0,
      "58355458924e0fd100cd79b237e3573ae47e6f10eced53c1826457bf40aed952",
      "d0991ef5f1f81d5446b4f433b7a25fee48ca911ff00ee33d9f73924d3fb8968f" },
    { "wdb_rivers_h.b",   4651814,  5775128, 0,
      "cdf877add1216068705170e485a6a336332b447fb767b4e30e2de7a2c05da46d",
      "0e527be225bf05c4a85286b4602ddf8445f12adae261122fd8451bed8d7fac82" },
    { "gshhs_0.rim",     73026349, 89496428, 1,
      "dc8b84d2dbf233a245da820ef6f5e92f523aba87bc8626c4124239ff251122e2",
      "365c4c2b961538dc1104b774e71aa3814b80c65ab86855e4d817c7f58650a007" },
    { "rangs_0.cat",       185561,   259200, 1,
      "c4a1457240d84bf967316d84a9229d8d2f240da8375b7b05d0c9bfa45e67bb74",
      "5e56edd726e0a34936c1e2ca83d01f1b78b4848a42ef191a3af9e8247a2489ef" },
    { "rangs_0.cel",      2226285,  6518664, 1,
      "4d3da297f845a058f0e624b9cab52dee19c966e51759435dace39ecda294b573",
      "bf0cd11e168940a381441f7dfb1c621fe7f924a0004c53882daaa86acd4a9bf5" },
    { "wdb_borders_f.b",  5022927,  6035296, 1,
      "0f6f5f63ea6c7e31ee3ac69f91bfa08884c7a06db42bec54ab403347df1af223",
      "a2d844f6a7df28148c7e1dc01fe6ec68b69ffefebb34bd7fa68c2b67a40b5afa" },
    { "wdb_rivers_f.b",  16288470, 21753168, 1,
      "631ce1354644171992352d372f491e3b50de27e4a732084338fc5ec98d970444",
      "bde3923ad03c6ba3675fd88fb0d54383e57bc335ce700bde814184aa1f34637a" },
};

static const MapDataFile* findMapDataFile (const QString& name)
{
    const QByteArray utf8 = name.toUtf8 ();
    for (const MapDataFile& f : kFiles) {
        if (utf8 == f.name)
            return &f;
    }
    return nullptr;
}

static QByteArray sha256Hex (const QByteArray& data)
{
    QCryptographicHash hash (QCryptographicHash::Sha256);
    hash.addData (data);
    return hash.result ().toHex ();
}

static bool fileHasExpectedDigest (const QString& path, const MapDataFile& f)
{
    QFile file (path);
    if (!file.open (QIODevice::ReadOnly) || file.size () != f.plainSize)
        return false;
    QCryptographicHash hash (QCryptographicHash::Sha256);
    while (!file.atEnd ()) {
        const QByteArray chunk = file.read (1 << 20);
        if (chunk.isEmpty () && file.error () != QFileDevice::NoError)
            return false;
        hash.addData (chunk);
    }
    return hash.result ().toHex () == QByteArray (f.plainSha256);
}

//-------------------------------------------------------------------------------
QString DialogDownloadMaps::installDir ()
{
    // One source of truth with the readers' search path.
    return Util::pathGshhsExtra ();
}

//-------------------------------------------------------------------------------
static bool bz2Decompress (const QByteArray& in, QByteArray *plainOut)
{
    // Same pattern as FileLoaderGRIB's wave-decompression helper: the
    // stream struct must be zero-initialised, and next_in is char* by API.
    bz_stream stream = {};
    if (BZ2_bzDecompressInit (&stream, 0, 0) != BZ_OK)
        return false;
    QByteArray out;
    out.reserve (qMax (in.size () * 8, 65536));
    stream.next_in  = const_cast<char *> (in.constData ());
    stream.avail_in = static_cast<unsigned int> (in.size ());
    bool ok = false;
    while (true) {
        char chunk[65536];
        stream.next_out  = chunk;
        stream.avail_out = sizeof (chunk);
        const int ret = BZ2_bzDecompress (&stream);
        out.append (chunk, sizeof (chunk) - stream.avail_out);
        if (ret == BZ_STREAM_END) {
            ok = true;
            break;
        }
        // BZ_OK with no input left means the stream was truncated: the
        // partial output must never be written to disk.
        if (ret != BZ_OK || stream.avail_in == 0)
            break;
    }
    BZ2_bzDecompressEnd (&stream);
    if (!ok)
        return false;
    if (plainOut != nullptr)
        *plainOut = out;
    return true;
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
    bool haveHigh = true, haveFull = true;
    for (const MapDataFile& f : kFiles) {
        const QString path = installDir () + QString::fromLatin1 (f.name);
        if (!fileHasExpectedDigest (path, f)) {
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
            sizes.append (QString::number (f.compressedSize));
            total += f.compressedSize;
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
    failCurrentFile (reply->errorString ());
}

//-------------------------------------------------------------------------------
// Drop the reply and retry the same file with exponential backoff: both
// transient transport failures and a digest mismatch (truncated/corrupt
// transfer) can succeed on a fresh request. Only after the retry budget is
// exhausted do we stop and leave any previously installed file untouched.
//-------------------------------------------------------------------------------
void DialogDownloadMaps::failCurrentFile (const QString& reason)
{
    if (cancelled || reply == nullptr)
        return;
    reply->deleteLater ();
    reply = nullptr;
    if (attempts < 5) {
        attempts++;
        const int waitMs = qMin (1000 * (1 << (attempts - 1)), 15000);
        info->setText (tr("Download problem (%1) - retry %2 of 5 in %3 s...")
                               .arg (reason).arg (attempts).arg (waitMs / 1000));
        QTimer::singleShot (waitMs, this, [&] { retryCurrentFile (); });
        return;
    }
    btHigh->setEnabled (true);
    btFull->setEnabled (true);
    btClose->setText (tr("Not now"));
    bar->setVisible (false);
    info->setText (tr("Download failed: %1").arg (reason));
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
    const MapDataFile *meta = findMapDataFile (name);
    if (meta == nullptr) {
        failCurrentFile (tr("unknown map file %1").arg (name));
        return;
    }
    // Verify the compressed transfer first: a truncated response may still
    // decompress to a non-empty prefix, which used to be installed as if it
    // were a complete map file.
    if (quint64 (buffer.size ()) != meta->compressedSize
        || sha256Hex (buffer) != QByteArray (meta->sha256)) {
        failCurrentFile (tr("checksum mismatch for %1").arg (name));
        return;
    }
    QByteArray plain;
    if (!bz2Decompress (buffer, &plain)) {
        failCurrentFile (tr("could not unpack %1").arg (name));
        return;
    }
    if (qint64 (plain.size ()) != meta->plainSize
        || sha256Hex (plain) != QByteArray (meta->plainSha256)) {
        failCurrentFile (tr("unpacked file %1 is corrupt or truncated").arg (name));
        return;
    }
    QDir dir;
    dir.mkpath (installDir ());
    // QSaveFile writes to a temporary file and renames it on commit(), so a
    // failure half-way can never leave a truncated map file in place.
    QSaveFile out (installDir () + name);
    if (!out.open (QIODevice::WriteOnly)
        || out.write (plain) != plain.size ()
        || !out.commit ()) {
        failCurrentFile (tr("cannot write %1").arg (name));
        return;
    }
    doneBytes += quint64 (sizes.at (index).toULongLong ());
    bar->setValue (int (doneBytes / (1024 * 1024)));
    reply->deleteLater ();
    reply = nullptr;
    startNextFile ();
}
