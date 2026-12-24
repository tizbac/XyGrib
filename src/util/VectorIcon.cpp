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

#include "VectorIcon.h"

#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>

namespace {

class SvgIconEngine : public QIconEngine
{
    public:
        explicit SvgIconEngine (const QString& path) : m_path (path) {}

        void paint (QPainter *painter, const QRect &rect,
                    QIcon::Mode mode, QIcon::State) override
        {
            if (painter == nullptr)
                return;
            QSvgRenderer renderer (m_path);
            if (!renderer.isValid ())
                return;
            painter->save ();
            if (mode == QIcon::Disabled)
                painter->setOpacity (painter->opacity () * 0.35);
            renderer.render (painter, QRectF (rect));
            painter->restore ();
        }

        QSize actualSize (const QSize &size, QIcon::Mode,
                          QIcon::State) override
        {
            return size;
        }

        QPixmap pixmap (const QSize &size, QIcon::Mode mode,
                        QIcon::State state) override
        {
            return scaledPixmap (size, mode, state, 1.0);
        }

        QPixmap scaledPixmap (const QSize &size, QIcon::Mode mode,
                              QIcon::State state, qreal scale) override
        {
            if (!(scale > 0.0))
                scale = 1.0;
            const QSize physical (qMax (1, qRound (size.width () * scale)),
                                  qMax (1, qRound (size.height () * scale)));
            QPixmap pm (physical);
            pm.fill (Qt::transparent);
            pm.setDevicePixelRatio (scale);
            QPainter p (&pm);
            paint (&p, QRect (QPoint (0, 0), size), mode, state);
            return pm;
        }

        QString key () const override { return QStringLiteral ("xygrib-svg:") + m_path; }
        QIconEngine *clone () const override { return new SvgIconEngine (m_path); }
        bool isNull () override { return !QFile::exists (m_path); }

    private:
        QString m_path;
};

} // namespace

QIcon vectorIcon (const QString& svgPath)
{
    return QIcon (new SvgIconEngine (svgPath));
}

QPixmap vectorPixmap (const QString& svgPath, const QSize& logicalSize,
                      qreal devicePixelRatio)
{
    SvgIconEngine engine (svgPath);
    return engine.scaledPixmap (logicalSize, QIcon::Normal, QIcon::Off,
                                devicePixelRatio);
}
