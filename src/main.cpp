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

#include <QApplication>
#include <QScreen>
#include <QSurfaceFormat>
#include <QTranslator>
#include <QTime>
#include <QMessageBox>
#include <QImageWriter>
#include <QPixmap>
#include <QTimer>

#include "MainWindow.h"
#include "MapGLCanvas.h"
#include "Terrain.h"
#include "Settings.h"
#include "Version.h"
#include "Font.h"
#include "Util.h"
#include "DataMeteoAbstract.h"
#include "ColorScale.h"

#include "Stylesheet.h"

//===========================================================
int main (int argc, char *argv[])
{
    QApplication app(argc, argv);

    bool foundAppData;

    QCoreApplication::setOrganizationName("openGribs");
    QCoreApplication::setOrganizationDomain("opengribs.org");
    QCoreApplication::setApplicationName("XyGrib");

    Util::setSetting("AppVersion", Version::getCompleteName());


#ifdef Q_OS_MACX
    if ( QSysInfo::MacintoshVersion > QSysInfo::MV_10_8 )
    {   // fix Mac OS X 10.9 (mavericks) font issue
        // https://bugreports.qt-project.org/browse/QTBUG-32789
        QFont::insertSubstitution(".Lucida Grande UI", "Lucida Grande");
    }
    // fix the "currentPath bug" in Mac OS X 10.9 (mavericks) 
    QDir::setCurrent (QDir::cleanPath(QCoreApplication::applicationDirPath()+"/../../.."));
#endif

    // Remove warning:
    // qt.network.ssl: QSslSocket: cannot resolve SSLv2_client_method
    QLoggingCategory::setFilterRules("qt.network.ssl.warning=false");

    //----------------------------------------------------------
    // Find/initialize application settings files
    //----------------------------------------------------------
    Settings::initializeSettingsDir();
    Settings::initializeGribFilesDir();

    //----------------------------------------------------------
    // Find application data files
    //----------------------------------------------------------
    foundAppData = Settings::findAppDataDir();

   //----------------------------------------------------------
    // Fonts
    //----------------------------------------------------------
    Font::loadAllFonts();

    //----------------------------------------------------------
    // Load language
    //----------------------------------------------------------
    QTranslator trXygrib;
    QTranslator trSystem;

    // A. Degwerth [Cassidian]: added new parsing of command line options
    // added new Command line option "-Ini:<key>=<value>" to make it possible to replace
    // ini-entries via the command line.
    // e.g. zygrip.exe -Ini:appLanguage=ar starts zygrib always with the arabic UI
    bool openLatestGribFile = true;
    bool shiftsWindow = false;
    //--
    // check if we have commandline arguments which should replace some INI settings
    //--
    QStringList cmdLineArgs = QApplication::arguments();
    
    foreach(QString str, cmdLineArgs)
    {
        //qDebug() << "CommandLineArg: " << str;
        if (str.startsWith("-Ini:", Qt::CaseInsensitive))
        {
            // replace all "
            str.remove("\"");
            str.remove("-Ini:", Qt::CaseInsensitive);

            QStringList kv = str.split("=");
            if (kv.size() == 2)
            {
                // put the values into the ini
                Util::setSetting(kv[0].trimmed(),kv[1].trimmed());
                //qDebug() << "Overwrite INI:" << kv[0].trimmed() << "=" << kv[1].trimmed();
            }
        }
        else if (str == "-n")
        {
            openLatestGribFile = false;
        }
        else if (str == "-sw")
        {
            shiftsWindow = true;
        }
    }

    QString lang = Util::getSetting("appLanguage", "").toString();
    if (lang == "") {
        //----------------------------------------------------------
        // first call of XyGrib : choice language
        //----------------------------------------------------------
        DialogChooseLang langChooser (nullptr, "");
        langChooser.exec ();
        lang = langChooser.getLanguage();
        Util::setSetting("appLanguage", lang);
    }

    //-----------------------------------------------
    // Set language
    //-----------------------------------------------
    if (lang == "fr") {
        QLocale::setDefault(QLocale("fr_FR"));
        trSystem.load( QString("qt_fr"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "fi") {
        QLocale::setDefault(QLocale("fi_FI"));
        trSystem.load( QString("qt_fi"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "de") {
        QLocale::setDefault(QLocale("de_DE"));
        trSystem.load( QString("qt_de"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "ru") {
        QLocale::setDefault(QLocale("ru_RU"));
        trSystem.load( QString("qt_ru"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "pl") {
        QLocale::setDefault(QLocale("pl_PL"));
        trSystem.load( QString("qt_pl"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "pt") {
        QLocale::setDefault(QLocale("pt_PT"));
        trSystem.load( QString("qt_pt"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "es") {
        QLocale::setDefault(QLocale("es_ES"));
        trSystem.load( QString("qt_es"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "it") {
        QLocale::setDefault(QLocale("it_IT"));
        trSystem.load( QString("qt_it"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "nl") {
        QLocale::setDefault(QLocale("nl_NL"));
        trSystem.load( QString("qt_nl"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "cz") {
        QLocale::setDefault(QLocale("cz_CZ"));
        trSystem.load( QString("qt_cz"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    // A. Degwerth [Cassidian] added Arabic language support
    else if (lang == "ar") {
        QLocale::setDefault(QLocale("ar_AR"));
        trSystem.load( QString("qt_ar"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "gr") {
        QLocale::setDefault(QLocale("gr_GR"));
        trSystem.load( QString("qt_gr"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "he") {
        QLocale::setDefault(QLocale("he_IL"));
        trSystem.load( QString("qt_he"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "cn") {
        QLocale::setDefault(QLocale("zh_CN"));
        trSystem.load( QString("qt_cn"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else { 	// e=English = default
        QLocale::setDefault(QLocale("en_US"));
    }
    //-----------------------------------------------
    // Set layout orientation
    //-----------------------------------------------
    if (lang == "ar" ) {
        QApplication::setLayoutDirection (Qt::RightToLeft);
    }
    else {
        QApplication::setLayoutDirection (Qt::LeftToRight);
    }

    //====================================================
    // Open main window
    //====================================================
    Util::setApplicationProxy ();

    // The map canvas shaders are desktop GLSL (#version 330 core), and the
    // canvas is a QOpenGLWidget: Qt composites it into the window with its
    // own context. Both must use the same API. Qt's default request is an
    // unspecified 2.0/compatibility format, which Wayland answers with an
    // OpenGL ES context -- a desktop-GL widget texture is then never
    // composited and the map stays black. On X11 / Mesa a 4.x compatibility
    // context happens to work, which is why the bug looked NVIDIA-only.
    // Install the canvas format as the application default so every context
    // belongs to the same API, but only when the driver can actually provide
    // it: otherwise Qt's defaults are left alone and the map falls back to
    // the raster renderer. This must not depend on the persisted renderer
    // choice: OpenGL is off by default (beta), and switching it on at
    // runtime from the Options menu would otherwise create a 3.3 core canvas
    // in a window whose compositing context still has Qt's default format,
    // leaving the map completely black instead of compositing the widget.
    if (! qEnvironmentVariableIsSet ("QT_XYGRIB_NO_GL")
        && mapGLContextAvailable ()) {
        QSurfaceFormat::setDefaultFormat (mapGLCanvasFormat ());
    }

    MainWindow *win = new MainWindow (800, 600);
    assert (win);
    //-----------------------------------------------------
    if (shiftsWindow) {
        QRect rsz = QGuiApplication::primaryScreen()->availableGeometry ();
        int ws = rsz.width ();
        int hs = rsz.height ();
        int x = win->x ();
        int y = win->y ();
        int w = win->width ();
        int h = win->height ();
        int d = 20;
        if (x+w+d < ws)
            x += d;
        else
            x = 0;
        if (y+h+d < hs)
            y += d;
        else
            y = 0;
        win->move (x, y);
    }
    //---------------------
    // dark skin?
    if (Util::getSetting("showDarkSkin", true).toBool()){
        app.setStyleSheet(menuStyleSheetDef);
        win->setStyleSheet(styleSheetDef);
    }
    win->show();
    //-------------------------------------------------------------------
    // Open file (command line parameter or last open)
    //-------------------------------------------------------------------
    // A. Degwerth [Cassidian] short modifications because the command line is parsed above
    if (openLatestGribFile) {
        QString filename = "";

        if (cmdLineArgs.size() > 1) {
            // find the last argument without "-"
            for(int i = 1; i < cmdLineArgs.size(); i++)
            {
                QString arg = cmdLineArgs[i];
                //qDebug() << "CommandLineArg: " << str;
                if (! arg.startsWith("-"))
                {
                    filename = arg;
                }
            }
            if(! QFile::exists(filename)) {
                filename = "";
            }
        }
        
        if (filename == "") {
            filename = Util::getSetting("gribFileName", "").toString();
        }
        if (QFile::exists(filename))
        {
            win->openMeteoDataFile (filename);
        }

    }
    //====================================================
    // TODO implement manual selection of data folder if appData not found
    if ( ! foundAppData ){
        // implement folder selection dialog via mainwindow method
    }


    // Deterministic screenshot capture for the screenshot regression tests:
    // XYGRIB_SCREENSHOT_FILE=/path/out.png renders the map once more after
    // the window has settled, grabs the Terrain widget (GL framebuffer
    // included) and quits. XYGRIB_SCREENSHOT_DELAY_MS tunes the settle wait.
    const QString screenshotFile = qEnvironmentVariable ("XYGRIB_SCREENSHOT_FILE");
    if (! screenshotFile.isEmpty ()) {
        int delayMs = qEnvironmentVariableIntValue ("XYGRIB_SCREENSHOT_DELAY_MS");
        if (delayMs <= 0)
            delayMs = 1800;
        QTimer::singleShot (delayMs, win, [win, screenshotFile] () {
            Terrain *terre = win->findChild<Terrain *> ();
            if (terre != nullptr) {
                terre->forceRedraw ();
                terre->repaint ();
            }
            QTimer::singleShot (250, win, [win, screenshotFile, terre] () {
                QPixmap shot;
                if (terre != nullptr) {
                    const QPoint pos = terre->mapTo (win, QPoint (0, 0));
                    if (QScreen *screen = win->screen ()) {
                        shot = screen->grabWindow (win->winId (), pos.x (),
                                                   pos.y (), terre->width (),
                                                   terre->height ());
                    }
                }
                if (shot.isNull () && terre != nullptr)
                    shot = terre->grab ();
                if (shot.isNull ())
                    shot = win->grab ();
                shot.save (screenshotFile, "PNG");
                QCoreApplication::quit ();
            });
        });
    }

    // check for new versions (not in headless screenshot runs)
    if (screenshotFile.isEmpty ())
        win->checkUpdates ();

    return QApplication::exec();
}
