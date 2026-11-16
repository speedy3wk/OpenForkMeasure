/**
 *  OSM
 *  Copyright (C) 2026  OpenForkMeasure

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef CHART_TIMELINEPLOT_H
#define CHART_TIMELINEPLOT_H

#include "xyplot.h"
#include "math/weighting.h"

#include <QVector>

namespace Chart {

//! A level-over-time chart that reads the source's own interval timeline, so
//! live analysis, live measurement and archived measurement all show the same
//! data through the same code.
class TimelinePlot : public XYPlot
{
    Q_OBJECT
    QML_NAMED_ELEMENT(TimelinePlot)
    QML_UNCREATABLE("Analysis plots are created by VariableChart")

public:
    explicit TimelinePlot(Settings *settings, QQuickItem *parent = Q_NULLPTR);

    Q_PROPERTY(double limitDb READ limitDb WRITE setLimitDb NOTIFY limitDbChanged)
    Q_PROPERTY(double correctionADb READ correctionADb WRITE setCorrectionADb NOTIFY correctionChanged)
    Q_PROPERTY(double correctionCDb READ correctionCDb WRITE setCorrectionCDb NOTIFY correctionChanged)
    Q_PROPERTY(QString unavailableReason READ unavailableReason WRITE setUnavailableReason NOTIFY unavailableReasonChanged)

    double limitDb() const noexcept;
    void setLimitDb(double limit);

    double correctionADb() const noexcept;
    void setCorrectionADb(double correction);

    double correctionCDb() const noexcept;
    void setCorrectionCDb(double correction);

    QString unavailableReason() const;
    void setUnavailableReason(const QString &reason);

    void setSettings(Settings *settings) noexcept override;
    void storeSettings() noexcept override;

signals:
    void limitDbChanged(double);
    void correctionChanged();
    void unavailableReasonChanged();

protected:
    SeriesItem *createSeriesFromSource(const Shared::Source &source) override;

private:
    void updateAxes();

    double m_limitDb = std::numeric_limits<double>::quiet_NaN();
    double m_correctionADb = 0;
    double m_correctionCDb = 0;
    QString m_unavailableReason;
};

} // namespace chart

#endif // CHART_TIMELINEPLOT_H
