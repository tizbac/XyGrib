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

#ifndef DIALOGDOWNLOADMAPS_H
#define DIALOGDOWNLOADMAPS_H

#include <QDialog>
#include <QStringList>

class QLabel;
class QProgressBar;
class QPushButton;
class QNetworkAccessManager;
class QNetworkReply;

/**
 * Optional high-resolution map data.
 *
 * The application ships the coarse GSHHS/WDBII levels and the RANGS 2-4
 * cells. The finer levels (GSHHS high/full, RANGS 0-1, WDBII h/f) are a
 * ~115 MB optional pack: this dialog downloads it on demand and installs
 * it in the writable user data directory (~/.local/share/xygrib on
 * Linux), which the GSHHS readers search before the application data
 * directory. Downloaded files are bzip2-compressed on the server.
 */
class DialogDownloadMaps : public QDialog
{
    Q_OBJECT

    public:
        explicit DialogDownloadMaps (QWidget *parent = nullptr);

        // The target directory (writable user data location).
        static QString installDir ();

    public slots:
        // tier: 0 = high detail (~23 MB), 1 = full detail (~115 MB).
        void startDownload (int tier);

    signals:
        // Emitted when every file is in place (the map should be refreshed).
        void downloadFinished ();

    private slots:
        void startNextFile ();
        void onFileFinished ();
        void onFileError ();

    private:
        void issueRequest ();
        void retryCurrentFile ();
        void failCurrentFile (const QString& reason);

    private:
        QNetworkAccessManager *nam;
        QNetworkReply *reply = nullptr;
        QStringList files;           // target file names
        QStringList sizes;           // compressed sizes, same order
        int index = -1;
        QByteArray buffer;
        quint64 doneBytes = 0;
        int attempts = 0;            // retries for the current file
        bool cancelled = false;

        QLabel *info = nullptr;
        QProgressBar *bar = nullptr;
        QPushButton *btHigh = nullptr;
        QPushButton *btFull = nullptr;
        QPushButton *btClose = nullptr;
};

#endif // DIALOGDOWNLOADMAPS_H
