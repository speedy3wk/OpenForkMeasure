/**
 *  OFM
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
#include "math/dose.h"
#include "workspace/workspacevalues.h"

#include <QColor>
#include <QList>
#include <QPolygonF>
#include <QVariantList>
#include <QVector>
#include <array>
#include <limits>

namespace Abstract {
class Source;
}

namespace math {
struct EnergyInterval;
struct TimelineCurveValues;
}

namespace Chart {

class TimelinePlot;

//! Selectable timeline curves. Interval curves show each interval's level;
//! running curves show the recording's assessment quantity so far and are
//! available from recording archives only.
enum TimelineCurve : int {
    LeqA, LeqC, DifferenceCA, ClockA, ClockC, PeakC, SlowMaximumA, FastMaximumA, Lex8h, Lae,
    //! One TWA curve per entry of math::occupationalDoses, in table order.
    TwaFirst, TimelineCurveCount = TwaFirst + int(math::occupationalDoseCount)
};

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

//! A selectable curve for the legend and the curve picker.
struct TimelineCurveEntry
{
    Q_GADGET
    QML_VALUE_TYPE(timelineCurveEntry)
    QML_UNCREATABLE("Timeline curve entries are created by TimelinePlot")
    Q_PROPERTY(int curve MEMBER curve FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QColor color MEMBER color FINAL)
    Q_PROPERTY(bool shown MEMBER shown FINAL)
    Q_PROPERTY(bool running MEMBER running FINAL)
    //! Limits of the profile rules on this curve, e.g. "≤ 99 dB"; empty without rules.
    Q_PROPERTY(QString limitText MEMBER limitText FINAL)

public:
    int curve = 0;
    QString name;
    QColor color;
    bool shown = false;
    bool running = false;
    QString limitText;
    bool operator==(const TimelineCurveEntry &other) const
    {
        return curve == other.curve && name == other.name && color == other.color &&
               shown == other.shown && running == other.running && limitText == other.limitText;
    }
};

//! A profile limit drawn on a curve; values are corrected like the curve.
struct TimelineLimit
{
    int curve = 0;
    double limitDb = 0;
    //! Action values and warning levels are drawn dotted and do not fill.
    bool secondary = false;
    QString label;
};

//! Paints limits, exceedance, gaps, raster blocks and the provision of a
//! running raster window between the grid and the traces.
class TimelineDecorations : public PaintedItem
{
public:
    explicit TimelineDecorations(TimelinePlot *plot);
    void paint(QPainter *painter) override;

private:
    TimelinePlot *m_plot;
};

//! Uncorrected levels of one display interval; NaN where unavailable.
struct TimelinePoint
{
    double startSeconds = 0;
    double endSeconds = 0;
    //! Time the running values belong to.
    double curveSeconds = std::numeric_limits<double>::quiet_NaN();
    //! Start of the running raster window; it changes at each block boundary.
    double clockStartSeconds = std::numeric_limits<double>::quiet_NaN();
    std::array<double, TimelineCurveCount> values = unavailableValues();
    math::DosePercents dosePercent = unavailableDoses();
    bool gapBefore = false;
    //! The interval holds no usable level, independent of the shown curves.
    bool invalid = false;

    static std::array<double, TimelineCurveCount> unavailableValues()
    {
        std::array<double, TimelineCurveCount> result{};
        result.fill(std::numeric_limits<double>::quiet_NaN());
        return result;
    }
    static math::DosePercents unavailableDoses()
    {
        math::DosePercents result{};
        result.fill(std::numeric_limits<double>::quiet_NaN());
        return result;
    }
};

//! Line runs of one shown curve, corrected; a run never bridges a gap.
struct TimelineTrace
{
    int curve = 0;
    QColor color;
    float opacity = 1.f;
    QVector<QPolygonF> runs;
};

//! A level-over-time chart that reads the source's own interval timeline, so
//! live analysis, live measurement and archived measurement all show the same
//! data through the same code.
class TimelinePlot : public XYPlot
{
    Q_OBJECT
    QML_NAMED_ELEMENT(TimelinePlot)
    QML_UNCREATABLE("Plots are created by VariableChart")

public:
    //! Labels of the time axis. Automatic shows the wall clock, except for a short stretch of a live
    //! input, which stays elapsed time; Clock and Relative fix the choice. Without a trustworthy
    //! clock the axis shows elapsed time whatever the mode is.
    enum TimeAxisMode { Automatic, Clock, Relative };
    Q_ENUM(TimeAxisMode)
    //! Shortest visible span of a live input timeline that is labeled with the wall clock.
    static constexpr double liveClockSpanSeconds = 180;

    explicit TimelinePlot(Settings *settings, QQuickItem *parent = Q_NULLPTR);

    //! Evaluated profile rules; they supply limits, curve corrections and default curves.
    Q_PROPERTY(QList<workspace::ProfileRule> rules READ ruleEntries WRITE setRuleEntries
               NOTIFY rulesChanged FINAL)
    //! Measured location transfer; every curve is corrected from the same bands.
    Q_PROPERTY(workspace::LocationCorrection locationCorrection READ locationCorrectionValue
               WRITE setLocationCorrectionValue NOTIFY correctionChanged)
    Q_PROPERTY(QString unavailableReason READ unavailableReason WRITE setUnavailableReason NOTIFY unavailableReasonChanged)
    Q_PROPERTY(bool autoRange READ autoRange WRITE setAutoRange NOTIFY autoRangeChanged)
    Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY autoScaleChanged)
    //! Curves the shown sources provide, in display order.
    Q_PROPERTY(QList<Chart::TimelineCurveEntry> curveEntries READ curveEntries NOTIFY curvesChanged FINAL)
    Q_PROPERTY(bool defaultCurves READ defaultCurves NOTIFY curvesChanged FINAL)
    Q_PROPERTY(QColor limitColor READ limitColor WRITE setLimitColor NOTIFY limitColorChanged FINAL)
    Q_PROPERTY(bool showExceedance READ showExceedance WRITE setShowExceedance NOTIFY showExceedanceChanged FINAL)
    Q_PROPERTY(QColor exceedanceColor READ exceedanceColor WRITE setExceedanceColor NOTIFY exceedanceColorChanged FINAL)
    Q_PROPERTY(QColor effectiveExceedanceColor READ effectiveExceedanceColor NOTIFY exceedanceColorChanged FINAL)
    Q_PROPERTY(QList<Chart::TimelineLegendEntry> legendSources READ legendSources NOTIFY legendChanged FINAL)
    Q_PROPERTY(double intervalSeconds READ intervalSeconds NOTIFY legendChanged FINAL)
    Q_PROPERTY(bool hasLimits READ hasLimits NOTIFY curvesChanged FINAL)
    Q_PROPERTY(TimeAxisMode timeAxis READ timeAxis WRITE setTimeAxis NOTIFY timeAxisChanged FINAL)
    //! The shown sources share one trustworthy wall clock.
    Q_PROPERTY(bool clockAvailable READ clockAvailable NOTIFY clockChanged FINAL)
    //! The time axis currently shows the wall clock.
    Q_PROPERTY(bool clockAxis READ clockAxis NOTIFY clockChanged FINAL)

    QVariantList rules() const { return m_rules; }
    void setRules(const QVariantList &rules);
    QList<workspace::ProfileRule> ruleEntries() const;
    void setRuleEntries(const QList<workspace::ProfileRule> &rules);

    QVariantMap locationCorrection() const { return m_locationCorrection; }
    workspace::LocationCorrection locationCorrectionValue() const
    {
        return workspace::LocationCorrection::fromVariantMap(m_locationCorrection);
    }
    void setLocationCorrection(const QVariantMap &location);
    void setLocationCorrectionValue(const workspace::LocationCorrection &location)
    {
        setLocationCorrection(location.toVariantMap());
    }

    QString unavailableReason() const;
    void setUnavailableReason(const QString &reason);
    bool autoRange() const { return m_autoRange; }
    void setAutoRange(bool enabled);
    bool autoScale() const { return m_autoScale; }
    void setAutoScale(bool enabled);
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
    QList<TimelineCurveEntry> curveEntries() const { return m_curveEntries; }
    //! Whether the shown curves follow the profile instead of a stored choice.
    bool defaultCurves() const { return m_storedCurves.isEmpty(); }
    bool hasLimits() const { return !m_limits.isEmpty(); }
    TimeAxisMode timeAxis() const { return m_timeAxis; }
    void setTimeAxis(TimeAxisMode mode);
    bool clockAvailable() const { return m_clockAvailable; }
    bool clockAxis() const { return m_clockActive; }

    bool curveShown(int curve) const;
    //! Shown and delivered by a shown source; limits and traces follow this.
    bool curveDrawn(int curve) const;
    Q_INVOKABLE void setCurveShown(int curve, bool shown);
    //! Returns to the curves of the profile: LAeq and the curves its rules assess.
    Q_INVOKABLE void resetCurves();
    static QString curveName(int curve);
    //! The curve a rule assesses, or -1.
    static int ruleCurve(const QVariantMap &rule);
    static bool runningCurve(int curve);
    QColor curveColor(int curve, const QColor &sourceColor) const;
    static float curveOpacity(int curve);
    double curveCorrection(int curve) const;
    QVector<TimelineLimit> limits() const { return m_limits; }
    //! The provisional raster window rule with its remaining time, if any.
    QVariantMap provisionRule() const;

    Q_INVOKABLE void setViewport(double fromSeconds, double toSeconds);
    //! Shows a linked cursor at a time without a mouse position; a non-finite time clears it.
    Q_INVOKABLE void setCursorSeconds(double seconds) noexcept;
    //! The viewport resetAxis returns to; without one the reset follows the timeline.
    Q_INVOKABLE void setHomeViewport(double fromSeconds, double toSeconds);
    Q_INVOKABLE void resetAxis() override;
    //! Cursor readout as StyledText: cursor level, time and the shown curves per source.
    Q_INVOKABLE QString readoutText(qreal x, qreal y, const QColor &foreground) const;
    Q_INVOKABLE QString timeText(double seconds) const;

    QVector<TimelinePoint> timelinePoints(const Abstract::Source *source) const;
    QVector<TimelineTrace> timelineTraces(const Abstract::Source *source) const;
    QVector<TimelineTrace> timelineTraces(const QVector<TimelinePoint> &points, const QColor &sourceColor) const;
    QList<Shared::Source> visibleSources() const;

    void setSettings(Settings *settings) noexcept override;
    void storeSettings() noexcept override;

signals:
    void rulesChanged();
    void correctionChanged();
    void unavailableReasonChanged();
    void autoRangeChanged(bool);
    void autoScaleChanged(bool);
    void curvesChanged();
    void limitColorChanged();
    void showExceedanceChanged(bool);
    void exceedanceColorChanged();
    void legendChanged();
    void timeAxisChanged(int);
    void clockChanged();

protected:
    SeriesItem *createSeriesFromSource(const Shared::Source &source) override;

private:
    void connectSource(const Shared::Source &source);
    void updateAxes();
    //! Chooses the labels of the time axis from the mode, the visible span and the clock of the shown sources.
    void updateClock();
    double liveOriginMs() const;
    double sourceOffsetSeconds(const Abstract::Source *source) const;
    void updateLegend();
    void updateCurves();
    void updateCurveEntries();
    void loadCurves();
    QString profileKey() const;
    std::array<bool, TimelineCurveCount> profileCurves() const;
    std::array<bool, TimelineCurveCount> availableCurves() const;
    TimelinePoint pointFromInterval(const math::EnergyInterval &interval,
                                    const math::TimelineCurveValues *curves,
                                    unsigned int sampleRate, quint64 previousEnd) const;

    QVariantList m_rules;
    QVector<TimelineLimit> m_limits;
    QVariantMap m_locationCorrection;
    QHash<int, double> m_correctionDb;
    QString m_unavailableReason;
    bool m_autoRange = true;
    bool m_autoScale = true;
    std::array<bool, TimelineCurveCount> m_shown{};
    std::array<bool, TimelineCurveCount> m_available{};
    //! The stored curve choice for the current profile; empty follows the profile.
    QString m_storedCurves;
    QString m_profileKey;
    QList<TimelineCurveEntry> m_curveEntries;
    bool m_entriesDefault = true;
    bool m_entriesHaveLimits = false;
    QColor m_limitColor = QColor(QStringLiteral("#FF9B91"));
    bool m_showExceedance = true;
    QColor m_exceedanceColor;
    double m_homeFrom = std::numeric_limits<double>::quiet_NaN();
    double m_homeTo = std::numeric_limits<double>::quiet_NaN();
    QList<TimelineLegendEntry> m_legendSources;
    double m_intervalSeconds = 0;
    TimeAxisMode m_timeAxis = Automatic;
    bool m_clockAvailable = false;
    bool m_clockActive = false;
    TimelineDecorations m_decorations;
};

} // namespace chart

#endif // CHART_TIMELINEPLOT_H
