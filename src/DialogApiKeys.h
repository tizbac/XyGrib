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

#ifndef DIALOGAPIKEYS_H
#define DIALOGAPIKEYS_H

#include <QDialog>

class QLineEdit;

//---------------------------------------------------------------------------
// Small settings dialog for third-party data API credentials.
//
// Météo-France model APIs (Arpege, Arpege-EU, Arome) require a free
// account; the key entered here is stored in the XyGrib settings file
// (mfApiKey) and is only ever sent to public-api.meteofrance.fr.
//---------------------------------------------------------------------------
class DialogApiKeys : public QDialog
{
        Q_OBJECT
    public:
        explicit DialogApiKeys (QWidget *parent = nullptr);

    private slots:
        void slotAccept ();

    private:
        QLineEdit *leMfKey;
};

#endif // DIALOGAPIKEYS_H