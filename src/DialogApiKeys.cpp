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

#include "DialogApiKeys.h"

#include "Util.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

//-------------------------------------------------------------------------------
DialogApiKeys::DialogApiKeys (QWidget *parent)
    : QDialog (parent)
{
    setWindowTitle (tr("API keys"));

    QVBoxLayout *lay = new QVBoxLayout (this);

    QLabel *intro = new QLabel (tr(
            "Some weather models need a free API key from their provider.\n"
            "Keys are kept in the XyGrib settings file and are only sent to "
            "the provider itself."), this);
    intro->setWordWrap (true);
    lay->addWidget (intro);

    leMfKey = new QLineEdit (
            Util::getSetting ("mfApiKey", "").toString (), this);
    leMfKey->setPlaceholderText (tr("Météo-France API key"));
    leMfKey->setClearButtonEnabled (true);

    QFormLayout *form = new QFormLayout;
    form->addRow (tr("Météo-France :"), leMfKey);
    lay->addLayout (form);

    QLabel *mfHelp = new QLabel (tr(
            "Create a free account on "
            "<a href=\"https://portail-api.meteofrance.fr/web/en\">"
            "portail-api.meteofrance.fr</a>, subscribe to the AROME and/or "
            "ARPEGE model APIs, then paste the API key here (account menu → "
            "'My API' → choose the API → generate/copy the key)."), this);
    mfHelp->setWordWrap (true);
    mfHelp->setOpenExternalLinks (true);
    lay->addWidget (mfHelp);

    QDialogButtonBox *box = new QDialogButtonBox (
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel
            | QDialogButtonBox::Help, this);
    lay->addWidget (box);

    connect (box, &QDialogButtonBox::accepted, this, &DialogApiKeys::slotAccept);
    connect (box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect (box, &QDialogButtonBox::helpRequested, this, [] {
        QDesktopServices::openUrl (
                QUrl ("https://portail-api.meteofrance.fr/web/en"));
    });
}

//-------------------------------------------------------------------------------
void DialogApiKeys::slotAccept ()
{
    Util::setSetting ("mfApiKey", leMfKey->text ().trimmed ());
    accept ();
}