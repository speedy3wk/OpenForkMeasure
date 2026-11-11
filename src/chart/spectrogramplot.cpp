/**
 *  OSM
 *  Copyright (C) 2020  Pavel Smokotnin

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
#include "spectrogramplot.h"

using namespace Chart;

SpectrogramPlot::SpectrogramPlot(Settings *settings, QQuickItem *parent): FrequencyBasedPlot(settings, parent),
    m_min(-90), m_mid(-50), m_max(10), m_active(true)
{
    m_y.configure(AxisType::Linear, 0.f,    4.f,  4);
    setPointsPerOctave(48);
    setFlag(QQuickItem::ItemHasContents);
    m_y.setCentralLabel(m_y.min() - 1.f);
    m_y.setUnit("s");
    connect(this, SIGNAL(pointsPerOctaveChanged(unsigned int)), this, SLOT(update()));
}

void SpectrogramPlot::setSettings(Settings *settings) noexcept
{
    if (!settings || settings->value("type") != "Spectrogram")
        return;

    setHistorySeconds(settings->reactValue<SpectrogramPlot, int>(
        "historySeconds", this, &SpectrogramPlot::historySecondsChanged, m_historySeconds).toInt());
    FrequencyBasedPlot::setSettings(settings);
    setFloor(m_settings->reactValue<SpectrogramPlot, int>("floor", this, &SpectrogramPlot::floorChanged,
                                                        m_floor).toInt());
    setMin(m_settings->reactValue<SpectrogramPlot, int>("dBMin", this, &SpectrogramPlot::minChanged,
                                                        m_min).toInt());
    setMid(m_settings->reactValue<SpectrogramPlot, int>("dBMid", this, &SpectrogramPlot::midChanged,
                                                        m_mid).toInt());
    setMax(m_settings->reactValue<SpectrogramPlot, int>("dBMax", this, &SpectrogramPlot::maxChanged,
                                                        m_max).toInt());
}

void SpectrogramPlot::storeSettings() noexcept
{
    if (!m_settings)
        return;

    FrequencyBasedPlot::storeSettings();
    m_settings->setValue("type", "Spectrogram");
    m_settings->setValue("dBMin", m_min);
    m_settings->setValue("dBMid", m_mid);
    m_settings->setValue("dBMax", m_max);
    m_settings->setValue("floor", m_floor);
    m_settings->setValue("historySeconds", m_historySeconds);
}

int SpectrogramPlot::max() const
{
    return m_max;
}

void SpectrogramPlot::setMax(int max)
{
    max = qBound(-197, max, 20);
    if (max <= m_mid)
        setMid(max - 1);
    if (m_max != max) {
        m_max = max;
        emit maxChanged(m_max);
        update();
    }
}

int SpectrogramPlot::floor() const
{
    return m_floor;
}

void SpectrogramPlot::setFloor(int floor)
{
    floor = qBound(-200, floor, 17);
    if (floor >= m_min)
        setMin(floor + 1);
    if (m_floor != floor) {
        m_floor = floor;
        emit floorChanged(m_floor);
        update();
    }
}

int SpectrogramPlot::historySeconds() const
{
    return m_historySeconds;
}

void SpectrogramPlot::setHistorySeconds(int seconds)
{
    seconds = qBound(1, seconds, 60);
    if (m_historySeconds != seconds) {
        m_historySeconds = seconds;
        m_y.configure(AxisType::Linear, 0.f, static_cast<float>(seconds), 4);
        emit historySecondsChanged(seconds);
        update();
    }
}

bool SpectrogramPlot::active() const
{
    return m_active;
}

void SpectrogramPlot::setActive(bool active)
{
    if (m_active != active) {
        m_active = active;
        emit activeChanged(m_active);
        update();
    }
}

int SpectrogramPlot::mid() const
{
    return m_mid;
}

void SpectrogramPlot::setMid(int mid)
{
    mid = qBound(-198, mid, 19);
    if (mid <= m_min)
        setMin(mid - 1);
    if (mid >= m_max)
        setMax(mid + 1);
    if (m_mid != mid) {
        m_mid = mid;
        emit midChanged(m_mid);
        update();
    }
}

int SpectrogramPlot::min() const
{
    return m_min;
}

void SpectrogramPlot::setMin(int min)
{
    min = qBound(-199, min, 18);
    if (min <= m_floor)
        setFloor(min - 1);
    if (min >= m_mid)
        setMid(min + 1);
    if (m_min != min) {
        m_min = min;
        emit minChanged(m_min);
        update();
    }
}
