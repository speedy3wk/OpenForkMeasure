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
#include "painteditem.h"

#include <QColor>
#include <QList>
#include <QVector>
#include <limits>

namespace Abstract {
class Source;
}

namespace soundlevel {
struct EnergyInterval;
}

namespace Chart {

class TimelinePlot;

//! A shown source in the timeline legend.
struct TimelineLegendEntry
{
    Q_GADGET
    QML_VALUE_TYPE(timelineLegendEntry)
    QML_UNCREATABLE("Timeline legend entries are created by TimelinePlot")
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QColor color MEMBER color FINAL)

public:
    QString name;
    QColor color;
    bool operator==(const TimelineLegendEntry &other) const
    {
        return name == other.name && color == other.color;
    }
};

//! The interval levels of one source at the cursor; corrections are applied.
struct TimelineReading
{
    QString name;
    QColor color;
    bool gap = false;
    double a = std::numeric_limits<double>::quiet_NaN();
    double c = std::numeric_limits<double>::quiet_NaN();
};

//! Paints the limit, the exceedance above it and the gaps between the grid
//! and the traces.
class TimelineDecorations : public PaintedItem
{
public:
    explicit TimelineDecorations(TimelinePlot *plot);
    void paint(QPainter *painter) override;

private:
    TimelinePlot *m_plot;
};

struct TimelinePoint
{
    double startSeconds = 0;
    double endSeconds = 0;
    double aDb = std::numeric_limits<double>::quiet_NaN();
    double cDb = std::numeric_limits<double>::quiet_NaN();
    bool aAvailable = false;
    bool cAvailable = false;
    bool gapBefore = false;
    //! The interval holds no usable level, independent of the shown curves.
    bool invalid = false;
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
    Q_PROPERTY(QColor limitColor READ limitColor WRITE setLimitColor NOTIFY limitColorChanged FINAL)
    Q_PROPERTY(bool showExceedance READ showExceedance WRITE setShowExceedance NOTIFY showExceedanceChanged FINAL)
    Q_PROPERTY(QColor exceedanceColor READ exceedanceColor WRITE setExceedanceColor NOTIFY exceedanceColorChanged FINAL)
    Q_PROPERTY(QColor effectiveExceedanceColor READ effectiveExceedanceColor NOTIFY exceedanceColorChanged FINAL)
    Q_PROPERTY(QList<Chart::TimelineLegendEntry> legendSources READ legendSources NOTIFY legendChanged FINAL)
    Q_PROPERTY(double intervalSeconds READ intervalSeconds NOTIFY legendChanged FINAL)
    Q_PROPERTY(double cTraceOpacity READ cTraceOpacityValue CONSTANT FINAL)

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
    QColor limitColor() const { return m_limitColor; }
    void setLimitColor(const QColor &color);
    bool showExceedance() const { return m_showExceedance; }
    void setShowExceedance(bool enabled);
    //! Invalid while the exceedance follows the limit color.
    QColor exceedanceColor() const { return m_exceedanceColor; }
    void setExceedanceColor(const QColor &color);
    QColor effectiveExceedanceColor() const;
    QList<TimelineLegendEntry> legendSources() const { return m_legendSources; }
    double intervalSeconds() const { return m_intervalSeconds; }

    Q_INVOKABLE void setViewport(double fromSeconds, double toSeconds);
    //! The viewport resetAxis returns to; without one the reset follows the timeline.
    Q_INVOKABLE void setHomeViewport(double fromSeconds, double toSeconds);
    Q_INVOKABLE void resetAxis() override;
    //! Interval levels of the selected sources at the given elapsed time.
    QList<TimelineReading> readoutAt(double seconds) const;
    //! Cursor readout as StyledText: cursor level, time and the interval levels per source.
    Q_INVOKABLE QString readoutText(qreal x, qreal y, const QColor &foreground) const;
    Q_INVOKABLE QString timeText(double seconds) const;

    QVector<TimelinePoint> timelinePoints(const Abstract::Source *source) const;
    QList<Shared::Source> visibleSources() const;

    static constexpr float cTraceOpacity = 0.45f;
    double cTraceOpacityValue() const { return cTraceOpacity; }

    void setSettings(Settings *settings) noexcept override;
    void storeSettings() noexcept override;

signals:
    void limitDbChanged(double);
    void correctionChanged();
    void unavailableReasonChanged();
    void autoRangeChanged(bool);
    void autoScaleChanged(bool);
    void curvesChanged();
    void limitColorChanged();
    void showExceedanceChanged(bool);
    void exceedanceColorChanged();
    void legendChanged();

protected:
    SeriesItem *createSeriesFromSource(const Shared::Source &source) override;

private:
    void connectSource(const Shared::Source &source);
    void updateAxes();
    void updateLegend();
    TimelinePoint pointFromInterval(const soundlevel::EnergyInterval &interval,
                                    unsigned int sampleRate, quint64 previousEnd) const;

    double m_limitDb = std::numeric_limits<double>::quiet_NaN();
    double m_correctionADb = 0;
    double m_correctionCDb = 0;
    QString m_unavailableReason;
    bool m_autoRange = true;
    bool m_autoScale = true;
    bool m_showA = true;
    bool m_showC = true;
    QColor m_limitColor = QColor(QStringLiteral("#FF9B91"));
    bool m_showExceedance = true;
    QColor m_exceedanceColor;
    double m_homeFrom = std::numeric_limits<double>::quiet_NaN();
    double m_homeTo = std::numeric_limits<double>::quiet_NaN();
    QList<TimelineLegendEntry> m_legendSources;
    double m_intervalSeconds = 0;
    TimelineDecorations m_decorations;
};

} // namespace chart

#endif // CHART_TIMELINEPLOT_H
