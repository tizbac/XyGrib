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

#ifndef VECTORICON_H
#define VECTORICON_H

#include <QIcon>
#include <QPixmap>
#include <QSize>
#include <QString>

// Qt's SVG icon plugin is not guaranteed to be present in minimal
// installations, so these helpers render the .svg files in data/img
// through QtSvg directly. The icon engine paints at whatever size the
// style or device pixel ratio asks for, keeping toolbar/menu icons crisp
// on HiDPI screens instead of upscaling 22 px bitmaps.
QIcon vectorIcon (const QString& svgPath);
QPixmap vectorPixmap (const QString& svgPath, const QSize& logicalSize,
                      qreal devicePixelRatio = 1.0);

#endif // VECTORICON_H
