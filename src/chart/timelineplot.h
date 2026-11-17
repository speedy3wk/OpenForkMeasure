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

#include <QVector>
#include <limits>

namespace Abstract {
class Source;
}

namespace Chart {

struct TimelinePoint
{
    double startSeconds = 0;
    double endSeconds = 0;
    double aDb = std::numeric_limits<double>::quiet_NaN();
    double cDb = std::numeric_limits<double>::quiet_NaN();
    bool aAvailable = false;
    bool cAvailable = false;
    bool gapBefore = false;
};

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
    Q_PROPERTY(bool autoRange READ autoRange WRITE setAutoRange NOTIFY autoRangeChanged)
    Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY autoScaleChanged)
    Q_PROPERTY(bool showA READ showA WRITE setShowA NOTIFY curvesChanged)
    Q_PROPERTY(bool showC READ showC WRITE setShowC NOTIFY curvesChanged)

    double limitDb() const noexcept;
    void setLimitDb(double limit);

    double correctionADb() const noexcept;
    void setCorrectionADb(double correction);

    double correctionCDb() const noexcept;
    void setCorrectionCDb(double correction);

    QString unavailableReason() const;
    void setUnavailableReason(const QString &reason);
    bool autoRange() const { return m_autoRange; }
    void setAutoRange(bool enabled);
    bool autoScale() const { return m_autoScale; }
    void setAutoScale(bool enabled);
    bool showA() const { return m_showA; }
    void setShowA(bool enabled);
    bool showC() const { return m_showC; }
    void setShowC(bool enabled);
    Q_INVOKABLE void setViewport(double fromSeconds, double toSeconds);

    QVector<TimelinePoint> timelinePoints(const Abstract::Source *source) const;

    void setSettings(Settings *settings) noexcept override;
    void storeSettings() noexcept override;

signals:
    void limitDbChanged(double);
    void correctionChanged();
    void unavailableReasonChanged();
    void autoRangeChanged(bool);
    void autoScaleChanged(bool);
    void curvesChanged();

protected:
    SeriesItem *createSeriesFromSource(const Shared::Source &source) override;

private:
    void connectSource(const Shared::Source &source);
    void updateAxes();

    double m_limitDb = std::numeric_limits<double>::quiet_NaN();
    double m_correctionADb = 0;
    double m_correctionCDb = 0;
    QString m_unavailableReason;
    bool m_autoRange = true;
    bool m_autoScale = true;
    bool m_showA = true;
    bool m_showC = true;
};

} // namespace chart

#endif // CHART_TIMELINEPLOT_H
