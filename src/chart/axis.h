/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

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
#ifndef CHART_AXIS_H
#define CHART_AXIS_H
#include "painteditem.h"
#include "palette.h"

#include <QTimeZone>

#include <limits>
#include <optional>
#include <cmath>

namespace Chart
{

enum AxisType { Linear, Logarithmic };
enum AxisDirection { Vertical, Horizontal };

class Axis : public PaintedItem
{
    Q_OBJECT
    static std::vector<float> ISO_LABELS;

public:
    Axis(AxisDirection d, const Palette& palette, QQuickItem* parent = Q_NULLPTR);
    void paint(QPainter* painter) noexcept override;

    float convert(float value, float size) const;
    float reverse(float value, float size, float max = NAN, float min = NAN) const noexcept;
    float coordToValue(float coord) const noexcept;
    qreal coordToValue(qreal coord) const noexcept;
    float valueToCoord(float value) const noexcept;

    void configure(AxisType type, float min, float max, unsigned int ticks = 0, float scale = 1.0f);
    void reset();
    void setReset(float min, float max);

    void beginGesture();
    bool applyGesture(qreal base, qreal move, qreal scale);

    float lowLimit() const noexcept;
    float highLimit() const noexcept;

    void setMin(float v);
    float min() const noexcept;

    void setScale(float v) noexcept;
    float scale() const noexcept;

    void setMax(float v) noexcept;
    float max() const noexcept;

    void setISOLabels() noexcept;
    void autoLabels(unsigned int ticks);
    void setLabels(std::vector<float> labels) noexcept;
    const std::vector<float>& labels() const noexcept { return m_labels; }
    void setTimeLabels(bool enabled) { m_timeLabels = enabled; }
    //! Labels time axes as wall-clock times: originEpochSeconds is the time of the axis value 0.
    //! A non-finite origin returns to elapsed-time labels.
    void setClock(double originEpochSeconds, const QTimeZone& zone);
    bool clockLabels() const noexcept { return std::isfinite(m_clockOrigin); }
    double clockOrigin() const noexcept { return m_clockOrigin; }
    const QTimeZone& clockZone() const noexcept { return m_clockZone; }
    //! m:ss below an hour, h:mm:ss above.
    static QString clockText(qint64 seconds);

    void setType(AxisType t) noexcept;
    AxisType type() const noexcept;

    float offset() const noexcept;
    void setOffset(float offset) noexcept;

    float centralLabel() const noexcept;
    void setCentralLabel(float central) noexcept;

    void setPeriodic(float p);
    float period() const noexcept;

    void setPeriodStart(float start);
    float periodStart() const noexcept;

    QString unit() const;
    void setUnit(const QString& unit);

    float helperValue() const;
    void setHelperValue(float helperValue);

public slots:
    void needUpdate();
    void parentWidthChanged();
    void parentHeightChanged();

signals:
    void minChanged(float);
    void maxChanged(float);
    void limitsChanged();
    void unitChanged(QString);
    void helperValueChanged();

private:
    friend class AxisGrid;
    void paintLayer(QPainter* painter, bool grid) noexcept;
    float fromPeriodicValue(const float& value) const noexcept;

    QQuickPaintedItem* m_gridItem;
    AxisType m_type = Linear;
    AxisDirection m_direction;
    const Palette& m_palette;
    std::vector<float> m_labels;
    float m_min, m_max, m_scale;
    float m_lowLimit, m_highLimit;
    float m_offset, m_centralLabel;
    float m_helperValue;
    std::optional<float> m_period;
    float m_periodStart;
    QString m_unit;
    bool m_timeLabels = false;
    double m_clockOrigin = std::numeric_limits<double>::quiet_NaN();
    QTimeZone m_clockZone;

    struct {
        float min = 0;
        float max = 0;
    } m_store, m_reset;
};
}
#endif // CHART_AXIS_H
